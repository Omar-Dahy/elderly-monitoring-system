"""Isolated review probes: execute only selected functions, never applications."""
from pathlib import Path
import ast,json,os
from collections import deque
from types import SimpleNamespace
from datetime import datetime
base=Path(__file__).resolve().parents[2]
recording=base/'raspberry-pi/recording/elderly_monitor_fixed.py'
service=base/'raspberry-pi/Halloooo.py'
def load_function(path,name,env):
 tree=ast.parse(path.read_text(encoding='utf-8'))
 node=next(n for n in tree.body if isinstance(n,ast.FunctionDef) and n.name==name)
 exec(compile(ast.Module(body=[node],type_ignores=[]),str(path),'exec'),env)
 return env[name]
results=[]
# Actual selected buffer manager, with deletion replaced by an in-memory recorder.
evicted=[]; env={'video_buffer':deque(),'MAX_SEGMENTS':10,'cleanup_old_segment':evicted.append,'print':lambda *a:None}
add=load_function(recording,'add_to_buffer',env)
for n in range(12):add('synthetic-'+str(n)+'.mp4')
assert len(env['video_buffer'])==10 and evicted==['synthetic-0.mp4','synthetic-1.mp4']
results.append('PASS: selected recording buffer evicts exactly the oldest two entries after 12 synthetic segments; no files created or deleted.')
# At a late-in-segment fall, 125 seconds of waiting can complete a third segment.
merged=[]; video_buffer=deque(['before.mp4'])
def fake_sleep(seconds):
 assert seconds==125
 video_buffer.extend(['during.mp4','after.mp4','extra.mp4'])
class InlineThread:
 def __init__(self,target,daemon):self.target=target
 def start(self):self.target()
env={'video_buffer':video_buffer,'SEGMENT_DURATION':60,'fall_in_progress':False,'fall_counter':0,'OUTPUT_DIR':'synthetic-output','time':SimpleNamespace(sleep=fake_sleep),'threading':SimpleNamespace(Thread=InlineThread),'os':SimpleNamespace(path=SimpleNamespace(exists=lambda p:True,join=os.path.join)),'datetime':datetime,'merge_videos':lambda files,path:merged.append(files),'print':lambda *a:None}
load_function(recording,'handle_fall_event',env)()
assert merged==[['during.mp4','after.mp4','extra.mp4']]
results.append('CONFIRMED ISSUE: late-in-segment fall selects during/after/extra after the fixed wait; the required before segment is omitted. Synthetic time and filenames only.')
# A process spawning successfully does not mean the RTSP publisher remains alive.
launched=[]
def dead_process(*args,**kwargs):
 launched.append(args);return SimpleNamespace(pid=123,returncode=1)
env={'commands_executed':False,'camera_started':False,'stop_camera':lambda:None,'subprocess':SimpleNamespace(Popen=dead_process,DEVNULL=-3),'os':os,'time':SimpleNamespace(sleep=lambda s:None),'print':lambda *a:None}
ok=load_function(service,'run_post_connect_commands',env)()
assert ok and env['camera_started'] and len(launched)==2
results.append('CONFIRMED ISSUE: streaming startup returns success and camera_started=True even with simulated exited MediaMTX/publisher processes; no process health check.')
# Notebook source syntax only: remove IPython shell escape lines, never install models.
nb=json.loads((base/'research/ayn.ipynb').read_text(encoding='utf-8'))
code='\n\n'.join(''.join(c['source']) for c in nb['cells'] if c['cell_type']=='code')
lines=code.splitlines(); filtered=[];continuation=False
for line in lines:
 if continuation or line.lstrip().startswith(('!','%')):
  continuation=line.rstrip().endswith('\\');continue
 filtered.append(line)
ast.parse('\n'.join(filtered))
results.append('PASS: notebook Python parses after filtering IPython shell commands; no notebook cells, package installers, models, networks, camera or datasets executed.')
(base/'docs/isolated-review-checks.txt').write_text('\n'.join(results)+'\n',encoding='utf-8')
for result in results:print(result)
