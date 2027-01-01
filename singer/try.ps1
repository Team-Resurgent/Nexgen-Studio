# Say a sentence, hear it sung.   try.ps1                       (or: try.ps1 "your own words" -Microphone "name")
param(
    [string]$Words = 'the morning light is on the hill',
    [string]$Microphone = '',
    [int]$Seconds = 6,
    [switch]$Wait          # for Enter before counting down
)
$ErrorActionPreference = 'Stop'
$env:PYTHONDONTWRITEBYTECODE = '1'

# The microphones ffmpeg can hear; the one chosen in the voice booth, if it is among them.
$ErrorActionPreference = 'Continue'
$listed = & ffmpeg -hide_banner -list_devices true -f dshow -i dummy 2>&1 | ForEach-Object { "$_" }
$ErrorActionPreference = 'Stop'
$all = @($listed | Where-Object { $_ -match '"(.+)" \(audio\)' } | ForEach-Object { $null = $_ -match '"(.+)" \(audio\)'; $Matches[1] })
if (-not $all) { throw 'ffmpeg found no microphone' }
if (-not $Microphone) {
    $saved = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Nexgen Studio\microphone.txt'
    if (Test-Path $saved) { $want = (Get-Content $saved -TotalCount 1); $Microphone = $all | Where-Object { $_ -eq $want } | Select-Object -First 1 }
}
if (-not $Microphone) {
    Write-Host 'Which microphone?'
    for ($i = 0; $i -lt $all.Count; $i++) { Write-Host ("  {0}. {1}" -f ($i + 1), $all[$i]) }
    $Microphone = $all[[int](Read-Host 'number') - 1]
}

$made = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Nexgen Studio\spoken'
New-Item -ItemType Directory -Force $made | Out-Null
$spoken = Join-Path $made 'me.wav'
$sung = Join-Path $made 'me-singing.wav'

Write-Host "`nMicrophone: $Microphone"
Write-Host "Say clearly, at your normal pace:  $Words" -ForegroundColor Yellow
if ($Wait) { $null = Read-Host 'Click here and press Enter when you are ready' }
foreach ($n in 3, 2, 1) { Write-Host "$n..."; Start-Sleep -Seconds 1 }
# The microphone is opened first: it takes a moment, and words said before it is open are lost.
$recorder = Start-Process ffmpeg -NoNewWindow -PassThru -ArgumentList "-y -hide_banner -loglevel error -f dshow -i `"audio=$Microphone`" -t $($Seconds + 1.5) -ac 1 -ar 48000 -c:a pcm_s16le `"$spoken`""
$null = $recorder.Handle
Start-Sleep -Milliseconds 1500
Write-Host "SPEAK NOW ($Seconds seconds)" -ForegroundColor Green
$recorder.WaitForExit()
if ($recorder.ExitCode) { throw 'the recording failed' }
Write-Host 'Got it. Turning it into singing...'
& python -P -B (Join-Path $PSScriptRoot 'speak.py') $spoken $Words $sung
if ($LASTEXITCODE) { throw 'it could not be sung' }

foreach ($file in $spoken, $sung) {
    Write-Host "playing $file"
    (New-Object System.Media.SoundPlayer $file).PlaySync()
}
