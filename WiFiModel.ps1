# 用同一份权重启动独立的 Wi-Fi 模型实例，密钥由本机 Windows 账户保护。
param([string]$Address,[int]$Port=18038)
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
if (!$Address) { $Address=(Get-Content -LiteralPath 'logs/wifi-address.txt' -Raw).Trim() }
if (!(Get-NetIPAddress -AddressFamily IPv4 -IPAddress $Address -ErrorAction SilentlyContinue)) {
    throw "Wi-Fi IP changed. Check the address and update ESP32 Base URL."
}
if (Get-NetTCPConnection -State Listen -LocalPort $Port -ErrorAction SilentlyContinue) {
    throw "Port $Port is already in use."
}
Add-Type -AssemblyName System.Security
$secret=[IO.File]::ReadAllBytes((Resolve-Path 'logs/wifi.dpapi').Path)
$env:LLAMA_API_KEY=[Text.Encoding]::UTF8.GetString([Security.Cryptography.ProtectedData]::Unprotect($secret,$null,'CurrentUser'))
try {
    & '../Qwen35-9B/runtime/llama-server.exe' -m '../Qwen35-9B/models/Qwen3.5-9B-Q4_K_M.gguf' --alias qwen3.5-9b --host $Address --port $Port --offline --no-mmproj --no-ui --no-agent --no-ui-mcp-proxy --no-slots --no-chat-input-special --parallel 1 -c 12288 -t 6 -tb 8 --poll 0 --device none -ngl 0 --cache-ram 0 --jinja --reasoning off --no-warmup
} finally {
    Remove-Item Env:LLAMA_API_KEY
}
