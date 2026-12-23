#ifndef WEBPAGE_H
#define WEBPAGE_H

const char* htmlPage = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Ayn WiFi Setup</title>
<style>
  body {
    text-align:center;
    margin-top:50px;
    font-family:Arial, sans-serif;
    background-color: #f0f0f0;
  }
  .container {
    max-width: 500px;
    margin: 0 auto;
    background: white;
    padding: 30px;
    border-radius: 10px;
    box-shadow: 0 2px 10px rgba(0,0,0,0.1);
  }
  h1 {
    color: #333;
    margin-bottom: 30px;
  }
  input[type="text"], input[type="password"] {
    width: 80%;
    padding: 10px;
    margin: 10px 0;
    border: 2px solid #ddd;
    border-radius: 5px;
    font-size: 16px;
  }
  button {
    padding: 12px 30px;
    margin: 10px 5px;
    font-size: 16px;
    border: none;
    border-radius: 5px;
    cursor: pointer;
    transition: background-color 0.3s;
  }
  #connectBtn {
    background-color: #4CAF50;
    color: white;
  }
  #connectBtn:hover:not(:disabled) {
    background-color: #45a049;
  }
  #disconnectBtn {
    background-color: #f44336;
    color: white;
  }
  #disconnectBtn:hover:not(:disabled) {
    background-color: #da190b;
  }
  button:disabled {
    background-color: #cccccc;
    cursor: not-allowed;
  }
  #status {
    font-size: 1.3em;
    margin-top: 25px;
    padding: 15px;
    border-radius: 5px;
    background-color: #e3f2fd;
  }
  #ssidName {
    font-weight: bold;
    color: #2196F3;
    font-size: 1.1em;
    margin-top: 10px;
  }
  .status-idle { color: #2196F3; background-color: #e3f2fd; }
  .status-connecting { color: #FF9800; background-color: #fff3e0; }
  .status-connected { color: #4CAF50; background-color: #e8f5e9; }
  .status-error { color: #f44336; background-color: #ffebee; }
</style>
</head>
<body>
<div class="container">
  <h1>🔌 Ayn WiFi Setup</h1>

  <div>
    <input type="text" id="ssid" placeholder="Enter WiFi SSID">
    <input type="password" id="password" placeholder="Enter WiFi Password">

    <div>
      <button id="connectBtn" onclick="connectWiFi()">Connect</button>
      <button id="disconnectBtn" onclick="disconnectWiFi()" disabled>Disconnect</button>
    </div>
  </div>

  <div id="status" class="status-idle">Status: Idle</div>
  <div id="ssidName"></div>
</div>

<script>
function updateButtons() {
  fetch('/status')
    .then(resp => resp.json())
    .then(data => {
      let status = document.getElementById('status');
      let ssidName = document.getElementById('ssidName');

      if(data.connected) {
        document.getElementById('connectBtn').disabled = true;
        document.getElementById('disconnectBtn').disabled = false;

        ssidName.innerText = "📡 Connected to: " + data.ssid;

        status.innerText = "✅ Status: Connected! IP: " + data.ip;
        status.className = 'status-connected';

      } else {
        document.getElementById('connectBtn').disabled = false;
        document.getElementById('disconnectBtn').disabled = true;

        ssidName.innerText = "";

        status.innerText = "⏳ Status: Idle";
        status.className = 'status-idle';
      }
    })
    .catch(error => {
      console.error('Error fetching status:', error);
    });
}

function connectWiFi() {
  let ssid = document.getElementById('ssid').value;
  let password = document.getElementById('password').value;
  let status = document.getElementById('status');
  let btn = document.getElementById('connectBtn');

  if(!ssid) {
    status.innerText = "⚠️ Status: Please enter SSID";
    status.className = 'status-error';
    return;
  }

  btn.disabled = true;
  status.innerText = "🔄 Status: Connecting...";
  status.className = 'status-connecting';

  fetch('/connect?ssid=' + encodeURIComponent(ssid) + '&password=' + encodeURIComponent(password))
    .then(response => response.text())
    .then(data => {
      if(data.includes("Connected")) {
        status.innerText = "✅ Status: " + data;
        status.className = 'status-connected';
      } else {
        status.innerText = "❌ Status: " + data;
        status.className = 'status-error';
      }
      updateButtons();
    })
    .catch(error => {
      status.innerText = "❌ Status: Connection Error";
      status.className = 'status-error';
      updateButtons();
    });
}

function disconnectWiFi() {
  let status = document.getElementById('status');
  let btn = document.getElementById('disconnectBtn');

  status.innerText = "🔄 Status: Disconnecting...";
  status.className = 'status-connecting';
  btn.disabled = true;

  fetch('/disconnect')
    .then(response => response.text())
    .then(data => {
      status.innerText = "⚠️ Status: " + data;
      status.className = 'status-error';
      updateButtons();
    })
    .catch(error => {
      status.innerText = "❌ Status: Error";
      status.className = 'status-error';
      updateButtons();
    });
}

// Update buttons on page load and every 2 seconds
updateButtons();
setInterval(updateButtons, 2000);
</script>

</body>
</html>
)rawliteral";

#endif
