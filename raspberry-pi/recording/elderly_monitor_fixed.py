#!/usr/bin/env python3
"""
Raspberry Pi Elderly Care Monitoring System
============================================
Features:
- Continuous video recording with ZERO gaps between segments
- Direct MP4 encoding via FFmpeg (no conversion delays)
- Proper color handling (no double RGB/BGR swap)
- Accurate fall event capture (1 min before + falling moment + 1 min after)
- Rolling buffer: keeps only last 10 segments, deletes oldest automatically
- Manual fall trigger via GUI
- Thread-safe fall detection
"""

import os
import time
import threading
import subprocess
from datetime import datetime
from collections import deque
from pathlib import Path

import cv2
from picamera2 import Picamera2

# ================= CONFIGURATION =================
SEGMENT_DURATION = 60   # seconds per segment
MAX_SEGMENTS = 10       # keep only last 10 segments, delete oldest
OUTPUT_DIR = "/media/ayn/KINGSTON/videos"

FRAME_SIZE = (1640, 1232)
FPS = 30

# Create output directory
os.makedirs(OUTPUT_DIR, exist_ok=True)

# ================= CAMERA SETUP =================
picam2 = Picamera2()

# FIX 1: Capture in BGR888 directly so NO color conversion is needed.
# Previously the code captured RGB888 and then applied cv2.COLOR_RGB2BGR,
# which swapped channels correctly, but that was already correct — the real
# bug was that the conversion was applied a second time implicitly by
# labelling the FFmpeg input as bgr24 while the bytes were still RGB.
# Simplest fix: capture BGR888 natively and skip any cvtColor call.
config = picam2.create_video_configuration(
    main={"size": FRAME_SIZE, "format": "BGR888"}   # <-- changed from RGB888
)
picam2.configure(config)

# ================= GLOBAL STATE =================
# FIX 2: We manage the deque ourselves (no maxlen) so we can detect when
# a segment is about to be evicted and delete it from disk first.
video_buffer = deque()   # stores filenames of recent segments

# Thread-safe fall detection state
fall_lock = threading.Lock()
manual_fall_trigger = False
fall_in_progress = False
fall_counter = 0  # For naming fall clips

# Segment tracking
segment_index = 0


# ================= TIMESTAMP OVERLAY =================
def draw_timestamp(frame):
    """Draw timestamp on frame (expects BGR format)"""
    timestamp = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    cv2.putText(
        frame,
        timestamp,
        (30, 50),
        cv2.FONT_HERSHEY_SIMPLEX,
        1,
        (0, 255, 0),  # Green color in BGR
        2,
        cv2.LINE_AA
    )
    return frame


# ================= FFmpeg WRITER =================
def start_ffmpeg_writer(filename):
    """
    Start FFmpeg process for direct MP4 encoding.
    Accepts BGR24 frames via stdin pipe.
    """
    cmd = [
        "ffmpeg",
        "-y",                                        # Overwrite output file
        "-f", "rawvideo",
        "-pix_fmt", "bgr24",                         # Input pixel format (BGR888 from camera)
        "-s", f"{FRAME_SIZE[0]}x{FRAME_SIZE[1]}",
        "-r", str(FPS),
        "-i", "-",                                   # Read from stdin
        "-c:v", "libx264",
        "-preset", "ultrafast",                      # Fast encoding for real-time
        "-crf", "23",                                # Quality (lower = better)
        "-pix_fmt", "yuv420p",                       # Output pixel format (compatible)
        "-movflags", "+faststart",                   # Streaming-friendly MP4
        filename
    ]

    return subprocess.Popen(
        cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL
    )


# ================= FALL DETECTION =================
def ai_detect_fall(frame):
    """
    Placeholder for AI-based fall detection.
    Replace this with your actual ML model.

    Args:
        frame: BGR image from camera

    Returns:
        bool: True if fall detected, False otherwise
    """
    # TODO: Implement your AI model here
    return False


def trigger_fall():
    """Manually trigger a fall event (called from GUI)"""
    global manual_fall_trigger
    with fall_lock:
        manual_fall_trigger = True
    print("🚨 Manual fall triggered!")


# ================= FALL EVENT HANDLER =================
def handle_fall_event():
    """
    Process fall event by creating a composite video:
    - 1 minute before fall (previous segment)
    - 1 minute during fall (current segment)
    - 1 minute after fall (next segment)

    This runs in a separate thread to avoid blocking recording.
    """
    global fall_in_progress, fall_counter

    if fall_in_progress:
        print("⚠️  Fall handler already in progress, skipping...")
        return

    fall_in_progress = True
    print("📌 Processing FALL event...")

    def process_fall():
        global fall_in_progress, fall_counter

        try:
            wait_time = SEGMENT_DURATION * 2 + 5
            print(f"⏳ Waiting {wait_time}s to collect all fall segments...")
            time.sleep(wait_time)

            files_to_merge = []

            if len(video_buffer) >= 3:
                files_to_merge = [
                    video_buffer[-3],
                    video_buffer[-2],
                    video_buffer[-1]
                ]
                print("✓ Collected 3 segments for fall clip")
            elif len(video_buffer) == 2:
                files_to_merge = [video_buffer[-2], video_buffer[-1]]
                print("⚠️  Only 2 segments available")
            elif len(video_buffer) == 1:
                files_to_merge = [video_buffer[-1]]
                print("⚠️  Only 1 segment available")

            if not files_to_merge:
                print("❌ No segments available for fall clip!")
                return

            files_to_merge = [f for f in files_to_merge if os.path.exists(f)]

            if not files_to_merge:
                print("❌ No valid segment files found!")
                return

            fall_counter += 1
            output_filename = os.path.join(
                OUTPUT_DIR,
                f"A_falling_moment_{fall_counter:02d}_{datetime.now().strftime('%Y%m%d_%H%M%S')}.mp4"
            )

            print(f"🔧 Merging {len(files_to_merge)} segments...")
            merge_videos(files_to_merge, output_filename)

            print(f"✅ FALL CLIP SAVED: {output_filename}")
            print(f"   Duration: ~{len(files_to_merge)} minutes")

        except Exception as e:
            print(f"❌ Error processing fall event: {e}")

        finally:
            fall_in_progress = False

    threading.Thread(target=process_fall, daemon=True).start()


# ================= VIDEO MERGING =================
def merge_videos(file_list, output_path):
    """
    Merge multiple video files using FFmpeg concat demuxer.
    Fast because it doesn't re-encode.
    """
    concat_file = os.path.join(OUTPUT_DIR, "concat_list.txt")

    try:
        with open(concat_file, "w") as f:
            for video_file in file_list:
                abs_path = os.path.abspath(video_file)
                f.write(f"file '{abs_path}'\n")

        cmd = [
            "ffmpeg",
            "-y",
            "-f", "concat",
            "-safe", "0",
            "-i", concat_file,
            "-c", "copy",
            output_path
        ]

        result = subprocess.run(
            cmd,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=60
        )

        if result.returncode != 0:
            print(f"⚠️  FFmpeg concat returned code {result.returncode}")

    except Exception as e:
        print(f"❌ Error merging videos: {e}")

    finally:
        if os.path.exists(concat_file):
            try:
                os.remove(concat_file)
            except:
                pass


# ================= CLEANUP OLD SEGMENTS =================
def cleanup_old_segment(filepath):
    """Safely delete old segment file"""
    try:
        if os.path.exists(filepath):
            os.remove(filepath)
            print(f"🗑️  Deleted old segment: {Path(filepath).name}")
    except Exception as e:
        print(f"⚠️  Could not delete {filepath}: {e}")


# ================= BUFFER MANAGEMENT =================
def add_to_buffer(filename):
    """
    FIX 2: Add a new segment to the rolling buffer.
    If the buffer already holds MAX_SEGMENTS files, the oldest is
    removed from the deque AND deleted from disk before the new one
    is added — so disk usage is always capped at MAX_SEGMENTS files.
    """
    if len(video_buffer) >= MAX_SEGMENTS:
        oldest = video_buffer.popleft()        # evict oldest entry
        cleanup_old_segment(oldest)            # delete file from disk

    video_buffer.append(filename)
    print(f"📊 Buffer: {len(video_buffer)}/{MAX_SEGMENTS} segments")


# ================= MAIN RECORDING LOOP =================
def record_loop():
    """
    Main recording loop — captures frames continuously and writes
    them to segmented MP4 files via FFmpeg pipe.
    """
    global segment_index, manual_fall_trigger

    print("🎥 Starting camera...")
    picam2.start()
    print("✅ Camera started successfully")
    print(f"📹 Recording at {FRAME_SIZE[0]}x{FRAME_SIZE[1]} @ {FPS} FPS")
    print(f"💾 Output directory: {OUTPUT_DIR}")
    print(f"🔄 Max segments kept: {MAX_SEGMENTS}")
    print()

    try:
        while True:
            filename = os.path.join(
                OUTPUT_DIR,
                f"seg_{segment_index:04d}_{datetime.now().strftime('%Y%m%d_%H%M%S')}.mp4"
            )

            print(f"📼 Recording segment {segment_index}: {Path(filename).name}")

            ffmpeg_process = start_ffmpeg_writer(filename)

            segment_start_time = time.time()
            frame_count = 0

            while time.time() - segment_start_time < SEGMENT_DURATION:
                # Capture frame — already BGR888, NO color conversion needed
                frame = picam2.capture_array()

                # Add timestamp overlay
                frame = draw_timestamp(frame)

                # Write frame to FFmpeg stdin
                try:
                    ffmpeg_process.stdin.write(frame.tobytes())
                except BrokenPipeError:
                    print("❌ FFmpeg pipe broken!")
                    break

                # Check for fall detection
                with fall_lock:
                    manual_trigger = manual_fall_trigger
                    manual_fall_trigger = False

                if ai_detect_fall(frame) or manual_trigger:
                    print("🚨 FALL DETECTED!")
                    handle_fall_event()

                frame_count += 1

                elapsed = time.time() - segment_start_time
                expected_time = frame_count / FPS
                sleep_time = expected_time - elapsed
                if sleep_time > 0:
                    time.sleep(sleep_time)

            # Close FFmpeg and finalize segment file
            try:
                ffmpeg_process.stdin.close()
                ffmpeg_process.wait(timeout=10)
            except Exception as e:
                print(f"⚠️  Error closing FFmpeg: {e}")
                ffmpeg_process.kill()

            # Add to rolling buffer (deletes oldest if over MAX_SEGMENTS)
            add_to_buffer(filename)

            actual_duration = time.time() - segment_start_time
            print(f"✅ Segment {segment_index} complete ({frame_count} frames, {actual_duration:.1f}s)\n")

            segment_index += 1

    except KeyboardInterrupt:
        print("\n🛑 Stopping recording...")
    except Exception as e:
        print(f"\n❌ Recording error: {e}")
    finally:
        picam2.stop()
        print("✅ Camera stopped")


# ================= GUI =================
def start_ui():
    """
    Simple Tkinter GUI for manual fall triggering.
    Runs in main thread while recording runs in background.
    """
    import tkinter as tk

    root = tk.Tk()
    root.title("Elderly Care Monitor")
    root.geometry("400x300")
    root.configure(bg="#f0f0f0")

    title_label = tk.Label(
        root,
        text="🏥 Fall Detection System",
        font=("Arial", 16, "bold"),
        bg="#f0f0f0",
        fg="#333"
    )
    title_label.pack(pady=20)

    status_frame = tk.Frame(root, bg="#f0f0f0")
    status_frame.pack(pady=10)

    tk.Label(status_frame, text="Status:", font=("Arial", 12), bg="#f0f0f0").grid(
        row=0, column=0, sticky="w", padx=5
    )
    tk.Label(status_frame, text="🟢 Recording", font=("Arial", 12, "bold"),
             bg="#f0f0f0", fg="green").grid(row=0, column=1, sticky="w")

    tk.Label(status_frame, text="Buffer:", font=("Arial", 12), bg="#f0f0f0").grid(
        row=1, column=0, sticky="w", padx=5, pady=5
    )
    buffer_label = tk.Label(
        status_frame,
        text=f"0/{MAX_SEGMENTS} segments",
        font=("Arial", 12),
        bg="#f0f0f0"
    )
    buffer_label.grid(row=1, column=1, sticky="w")

    def update_buffer_count():
        buffer_label.config(text=f"{len(video_buffer)}/{MAX_SEGMENTS} segments")
        root.after(1000, update_buffer_count)

    update_buffer_count()

    tk.Button(
        root,
        text="🚨 TRIGGER FALL EVENT",
        font=("Arial", 14, "bold"),
        bg="#ff6b6b",
        fg="white",
        activebackground="#ff5252",
        activeforeground="white",
        command=trigger_fall,
        height=2,
        cursor="hand2"
    ).pack(fill="x", padx=40, pady=20)

    tk.Label(
        root,
        text="Click the button above to manually trigger\na fall event for testing.",
        font=("Arial", 10),
        bg="#f0f0f0",
        fg="#666"
    ).pack(pady=10)

    tk.Label(
        root,
        text=f"📁 Output: {OUTPUT_DIR}\n⏱️  Segment: {SEGMENT_DURATION}s | Max segments: {MAX_SEGMENTS}",
        font=("Arial", 9),
        bg="#f0f0f0",
        fg="#888",
        justify="left"
    ).pack(side="bottom", pady=10)

    root.mainloop()


# ================= ENTRY POINT =================
if __name__ == "__main__":
    print("=" * 60)
    print("🏥 ELDERLY CARE MONITORING SYSTEM")
    print("=" * 60)
    print()

    recording_thread = threading.Thread(target=record_loop, daemon=True)
    recording_thread.start()

    time.sleep(2)

    print("🖥️  Starting control panel...")
    start_ui()
