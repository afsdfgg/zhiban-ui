#requires -version 5.1
<#
  一键下载 LX 音源脚本并喂给音乐源桥（可选同时写进设备配置）

  为什么需要它：桥里的 Node fetch 在部分网络环境下抓不到 lx-ms.pages.dev
  （fetch failed / 长时间挂起），而 curl.exe / Invoke-WebRequest 能抓。
  本脚本用系统下载器取脚本正文，再 POST /api/source {"code": "..."} 直接投喂给桥，
  绕开桥自己的下载环节。

  用法：
    pwsh zhiban-ui/tools/fetch_source.ps1
    pwsh zhiban-ui/tools/fetch_source.ps1 -Url https://lx-ms.pages.dev/src/allinone/latest.js
    pwsh zhiban-ui/tools/fetch_source.ps1 -Device http://192.168.1.23:9002
    pwsh zhiban-ui/tools/fetch_source.ps1 -File D:\music_source.js      # 用已下载好的脚本
    pwsh zhiban-ui/tools/fetch_source.ps1 -Out tools\music_source.js    # 顺手存一份

  参数：
    -Bridge  桥地址，默认 http://127.0.0.1:8766
    -Url     音源脚本链接，默认仓库音源整合（lx-ms.pages.dev allinone/latest.js）
    -Device  设备 web 地址（如 http://192.168.1.23:9002）；给了就把 桥地址 + 音源链接 写进设备
    -File    本地已下载的脚本路径，给了就跳过联网下载
    -Out     把脚本正文另存到这个路径（便于离线复用）
#>
[CmdletBinding()]
param(
  [string]$Bridge = 'http://127.0.0.1:8766',
  [string]$Url    = 'https://lx-ms.pages.dev/src/allinone/latest.js',
  [string]$Device = '',
  [string]$File   = '',
  [string]$Out    = ''
)

$ErrorActionPreference = 'Stop'
$UA = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/122.0 Safari/537.36'
$Bridge = $Bridge.TrimEnd('/')

function Say($msg, $color = 'Gray') { Write-Host $msg -ForegroundColor $color }

function Get-Text([string]$target) {
  $tmp = Join-Path ([IO.Path]::GetTempPath()) ('zb_src_' + [Guid]::NewGuid().ToString('N') + '.js')
  $ok = $false

  # 1) curl.exe（Windows 10+ 自带，最稳）
  $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
  if ($curl) {
    Say "→ curl.exe 下载 $target" 'DarkGray'
    & $curl.Source -sSL --max-time 90 --retry 2 -A $UA -o $tmp $target
    if ($LASTEXITCODE -eq 0 -and (Test-Path $tmp) -and (Get-Item $tmp).Length -gt 0) { $ok = $true }
  }

  # 2) 回退 Invoke-WebRequest
  if (-not $ok) {
    Say '→ curl 失败，改用 Invoke-WebRequest' 'DarkGray'
    try {
      Invoke-WebRequest -UseBasicParsing -Uri $target -OutFile $tmp -TimeoutSec 90 -UserAgent $UA | Out-Null
      if ((Test-Path $tmp) -and (Get-Item $tmp).Length -gt 0) { $ok = $true }
    } catch {
      Say "  Invoke-WebRequest 也失败：$($_.Exception.Message)" 'Yellow'
    }
  }

  if (-not $ok) { throw "下载失败：$target（可换网络，或用 -File 指定已下载的脚本）" }

  $text = [IO.File]::ReadAllText($tmp, [Text.Encoding]::UTF8)
  Remove-Item $tmp -Force -ErrorAction SilentlyContinue
  return $text
}

function Post-Json([string]$uri, $obj) {
  $bytes = [Text.Encoding]::UTF8.GetBytes(($obj | ConvertTo-Json -Compress -Depth 6))
  return Invoke-RestMethod -Method Post -Uri $uri -Body $bytes -ContentType 'application/json; charset=utf-8' -TimeoutSec 60
}

# ---------- 1. 健康检查 ----------
Say "桥：$Bridge" 'Cyan'
try {
  $health = Invoke-RestMethod -Uri "$Bridge/health" -TimeoutSec 8
  if (-not $health.ok) { throw '桥返回 ok=false' }
} catch {
  throw "桥不可达（$Bridge/health）：$($_.Exception.Message)`n先启动：node zhiban-ui/tools/music_hub.mjs --port 8766"
}
Say '  桥在线' 'Green'

# ---------- 2. 取脚本 ----------
if ($File) {
  if (-not (Test-Path -LiteralPath $File)) { throw "找不到脚本文件：$File" }
  Say "读本地脚本：$File" 'Cyan'
  $code = [IO.File]::ReadAllText((Resolve-Path -LiteralPath $File), [Text.Encoding]::UTF8)
} else {
  Say "音源：$Url" 'Cyan'
  $code = Get-Text $Url
}

if (-not $code -or $code.Length -lt 100) { throw "脚本内容为空或过短（$($code.Length) 字节），链接可能返回了错误页" }

# 头几行当作指纹，方便核对版本
$head = ($code -split "`r?`n" | Where-Object { $_.Trim() } | Select-Object -First 3) -join ' | '
$ver = ''
$m = [regex]::Match($code, '@version\s*([0-9][0-9.]*)')
if (-not $m.Success) { $m = [regex]::Match($code, 'version["'']?\s*[:=]\s*["'']?([0-9][0-9.]*)') }
if ($m.Success) { $ver = $m.Groups[1].Value }

Say ("  已取到 {0:N0} 字节" -f $code.Length) 'Green'
if ($ver) { Say "  版本：$ver" 'Green' }
Say "  指纹：$head" 'DarkGray'

if (-not ($code -match 'lx\.on|EVENT_NAMES|musicUrl')) {
  Say '  ⚠ 脚本里没找到 lx.on / EVENT_NAMES / musicUrl，可能不是 LX 音源，继续尝试加载' 'Yellow'
}

if ($Out) {
  $dir = Split-Path -Parent $Out
  if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
  [IO.File]::WriteAllText($Out, $code, (New-Object Text.UTF8Encoding($false)))
  Say "  已另存：$Out" 'Green'
}

# ---------- 3. 投喂给桥 ----------
Say '→ 投喂桥 /api/source' 'Cyan'
$res = $null
try {
  $res = Post-Json "$Bridge/api/source" @{ code = $code; url = $(if ($File) { '' } else { $Url }) }
} catch {
  $detail = ''
  if ($_.ErrorDetails -and $_.ErrorDetails.Message) { $detail = $_.ErrorDetails.Message }
  Say "  投喂失败：$($_.Exception.Message) $detail" 'Red'
  throw
}

$plat = @()
if ($res.platforms) { $plat = @($res.platforms) }
if ($res.ok) {
  Say ("  加载成功：平台 {0}" -f ($(if ($plat.Count) { $plat -join ',' } else { '（无）' }))) 'Green'
} else {
  Say "  已送达但桥加载失败：$($res.error)" 'Yellow'
}

# 顺手看下拉列表通不通（失败不影响音源加载结论）
try {
  $board = Invoke-RestMethod -Uri "$Bridge/api/list?board=hot" -TimeoutSec 20
  if ($board.ok) { Say ("  榜单自检：{0} {1} 条" -f $board.name, $board.count) 'Green' }
  else { Say "  榜单自检失败：$($board.error)" 'Yellow' }
} catch {
  Say "  榜单自检失败：$($_.Exception.Message)" 'Yellow'
}

# ---------- 4. 可选：写进设备 ----------
if ($Device) {
  $Device = $Device.TrimEnd('/')
  Say "→ 写入设备 $Device/api/music/source" 'Cyan'
  try {
    $dev = Post-Json "$Device/api/music/source" @{ hub = $Bridge; src = $Url }
    if ($dev.ok) {
      Say ("  设备已保存：hub={0} src={1}" -f $dev.hub, $dev.src) 'Green'
    } else {
      Say "  设备返回失败：$($dev.error)" 'Yellow'
    }
  } catch {
    Say "  写设备失败：$($_.Exception.Message)（确认设备已联网、端口 9002 可访问）" 'Yellow'
  }
}

Say '' 
Say '完成。设备端：「影音 → 音乐」点「刷新」即可看到榜单；点歌会自动经桥取链下载。' 'Cyan'
