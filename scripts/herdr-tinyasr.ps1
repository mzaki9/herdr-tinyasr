param(
  [Parameter(Position = 0)][string]$Action = "toggle",
  [Parameter(Position = 1)][string]$Arg = ""
)

$ErrorActionPreference = "SilentlyContinue"

$DataDir = Join-Path $env:USERPROFILE ".local\share\tinyasr"
$StateDir = Join-Path $env:TEMP "herdr-tinyasr"
$PidFile = Join-Path $StateDir "worker.pid"
$RawFile = Join-Path $StateDir "rec.f32"
$PartialFile = Join-Path $StateDir "partial.txt"
$LangFile = Join-Path $DataDir "lang"
$ModeFile = Join-Path $DataDir "mode"
$ActiveModeFile = Join-Path $StateDir "active_mode"
$Bin = Join-Path $DataDir "herdr_tinyasr.exe"
$Vad = Join-Path $DataDir "silero_vad.onnx"

function Get-AvailableLangs {
  $found = New-Object System.Collections.Generic.List[string]
  if (Test-Path $DataDir) {
    Get-ChildItem -Path $DataDir -Filter "*.tzf" | Sort-Object Name | ForEach-Object {
      foreach ($code in ($_.BaseName -split "-")) {
        if ($code -and -not $found.Contains($code)) { $found.Add($code) }
      }
    }
  }
  if ($found.Count -eq 0) { $found.Add("en") }
  return ,$found.ToArray()
}

function Get-ModelFor([string]$Target) {
  $files = Get-ChildItem -Path $DataDir -Filter "*.tzf" | Sort-Object Name
  foreach ($f in $files) {
    if ("-$($f.BaseName)-" -like "*-$Target-*") { return $f.FullName }
  }
  if ($files.Count -gt 0) { return $files[0].FullName }
  return $null
}

function Get-Lang {
  $langs = Get-AvailableLangs
  if (Test-Path $LangFile) {
    $l = (Get-Content -Raw $LangFile).Trim()
    if ($langs -contains $l) { return $l }
  }
  return $langs[0]
}

function Get-Mode {
  if (Test-Path $ModeFile) {
    $m = (Get-Content -Raw $ModeFile).Trim()
    if ($m -eq "clip" -or $m -eq "live") { return $m }
  }
  return "clip"
}

function Get-RecPid {
  if (-not (Test-Path $PidFile)) { return $null }
  $raw = (Get-Content -Raw $PidFile).Trim()
  $id = 0
  if (-not [int]::TryParse($raw, [ref]$id)) { return $null }
  if (Get-Process -Id $id -ErrorAction SilentlyContinue) { return $id }
  return $null
}

function Send-Text([string]$Text) {
  if (-not $Text) { return }
  Add-Type -AssemblyName System.Windows.Forms
  $escaped = $Text -replace '([+^%~(){}\[\]])', '{$1}'
  [System.Windows.Forms.SendKeys]::SendWait($escaped)
}

function Get-AudioDevice {
  if ($env:TINYASR_WIN_INPUT) { return $env:TINYASR_WIN_INPUT }
  $out = & ffmpeg -list_devices true -f dshow -i dummy 2>&1 | Out-String
  if ($out -match '"([^"]+)"\s+\(audio\)') { return "audio=$($Matches[1])" }
  return "audio=Microphone"
}

function Emit-State([bool]$Rec, [string]$Lang, [string]$Mode, [string]$Text = "", [string]$Partial = "", [string]$ErrorMsg = "") {
  $obj = @{
    recording = $Rec
    lang = $Lang
    mode = $Mode
    langs = @(Get-AvailableLangs)
    state_dir = $StateDir
    text = $Text
    partial = $Partial
  }
  if ($ErrorMsg) { $obj.error = $ErrorMsg }
  $obj | ConvertTo-Json -Compress
}

$lang = Get-Lang
$mode = Get-Mode

switch ($Action) {
  "status" {
    $rec = $null -ne (Get-RecPid)
    $partial = ""
    if ($rec -and (Test-Path $PartialFile)) {
      $partial = ((Get-Content -Raw $PartialFile) -replace "\r?\n", " ").Trim()
    }
    Emit-State -Rec $rec -Lang $lang -Mode $mode -Partial $partial
  }
  "langs" {
    @(Get-AvailableLangs) | ConvertTo-Json -Compress
  }
  "set-lang" {
    $langs = Get-AvailableLangs
    New-Item -ItemType Directory -Force -Path $DataDir | Out-Null
    if ($Arg -and ($langs -contains $Arg)) {
      Set-Content -NoNewline -Path $LangFile -Value $Arg
      $lang = $Arg
    }
    Emit-State -Rec ($null -ne (Get-RecPid)) -Lang $lang -Mode $mode
  }
  "toggle-lang" {
    $langs = Get-AvailableLangs
    New-Item -ItemType Directory -Force -Path $DataDir | Out-Null
    $idx = [Array]::IndexOf($langs, $lang)
    $nxt = $langs[($idx + 1) % $langs.Count]
    Set-Content -NoNewline -Path $LangFile -Value $nxt
    Emit-State -Rec ($null -ne (Get-RecPid)) -Lang $nxt -Mode $mode
  }
  "toggle-mode" {
    New-Item -ItemType Directory -Force -Path $DataDir | Out-Null
    $nxt = if ($mode -eq "clip") { "live" } else { "clip" }
    Set-Content -NoNewline -Path $ModeFile -Value $nxt
    Emit-State -Rec ($null -ne (Get-RecPid)) -Lang $lang -Mode $nxt
  }
  "live-worker" {
    $model = Get-ModelFor $lang
    $dev = Get-AudioDevice
    New-Item -ItemType Directory -Force -Path $StateDir | Out-Null
    Remove-Item -Force -Path $PartialFile
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = "cmd.exe"
    $psi.Arguments = "/c ffmpeg -loglevel error -f dshow -i `"$dev`" -ar 16000 -ac 1 -f f32le - | `"$Bin`" stream `"$model`" `"$Vad`" `"$lang`" 0 1 `"$PartialFile`""
    $psi.RedirectStandardOutput = $true
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $p = [System.Diagnostics.Process]::Start($psi)
    while (-not $p.StandardOutput.EndOfStream) {
      $line = $p.StandardOutput.ReadLine()
      if ($line -and $line.StartsWith("COMMIT`t")) {
        $txt = $line.Substring(7).Trim()
        if ($txt) { Send-Text ($txt + " ") }
      }
    }
    Remove-Item -Force -Path $PartialFile, $PidFile
  }
  "toggle" {
    $recPid = Get-RecPid
    if ($null -ne $recPid) {
      $activeMode = if (Test-Path $ActiveModeFile) { (Get-Content -Raw $ActiveModeFile).Trim() } else { "clip" }
      Stop-Process -Id $recPid -Force
      Remove-Item -Force -Path $PidFile, $ActiveModeFile, $PartialFile
      if ($activeMode -eq "live") {
        Emit-State -Rec $false -Lang $lang -Mode $mode
        break
      }
      if (-not (Test-Path $RawFile) -or (Get-Item $RawFile).Length -lt 4000) {
        Remove-Item -Force -Path $RawFile
        Emit-State -Rec $false -Lang $lang -Mode $mode
        break
      }
      $model = Get-ModelFor $lang
      $out = & $Bin clip $model $Vad $lang 0 0 $RawFile
      Remove-Item -Force -Path $RawFile
      $text = (($out | Where-Object { $_ }) -join " ").Trim()
      if ($text) { Send-Text ($text + " ") }
      Emit-State -Rec $false -Lang $lang -Mode $mode -Text $text
    } else {
      if (-not (Test-Path $Bin)) {
        Emit-State -Rec $false -Lang $lang -Mode $mode -ErrorMsg "missing herdr_tinyasr.exe binary"
        exit 1
      }
      New-Item -ItemType Directory -Force -Path $StateDir | Out-Null
      Set-Content -NoNewline -Path $ActiveModeFile -Value $mode
      if ($mode -eq "live") {
        $p = Start-Process -FilePath "powershell.exe" -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" live-worker" -WindowStyle Hidden -PassThru
        Set-Content -NoNewline -Path $PidFile -Value $p.Id
      } else {
        Remove-Item -Force -Path $RawFile
        $dev = Get-AudioDevice
        $p = Start-Process -FilePath "ffmpeg" -ArgumentList "-y -loglevel error -f dshow -i `"$dev`" -ar 16000 -ac 1 -f f32le `"$RawFile`"" -WindowStyle Hidden -PassThru
        Set-Content -NoNewline -Path $PidFile -Value $p.Id
      }
      Emit-State -Rec $true -Lang $lang -Mode $mode
    }
  }
}
