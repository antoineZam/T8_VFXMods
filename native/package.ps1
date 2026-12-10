# Builds the release zip dist\MishimaSparks-<version>.zip from what build.bat built (run by "build.bat package").
# Checks first: every test passes, the .asi's version resource is the version of src\version.h, the README names it,
# dinput8.dll is the official Ultimate ASI Loader 9.7.0. Prints the sha256 of each file (also in dist\*.sha256.txt).
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$version = (Select-String -Path src\version.h -Pattern '#define MS_VERSION "([^"]+)"').Matches[0].Groups[1].Value
$name = "MishimaSparks-$version"
$loader = 'third_party\Ultimate-ASI-Loader\dinput8.dll'
$loaderSha = '6203C5A0BA1F8C5C77C7C12C33BE178A5057063EF1DA265EB0A546495C6E6A4E'

# 1. Tests
$failed = @()
foreach ($t in 'hook_test', 'decide_test', 'settings_test', 'schedule_test', 'rollback_test', 'datacheck_test') {
    & ".\build\$t.exe" | Out-Null
    if ($LASTEXITCODE -ne 0) { $failed += $t }
}
if (Get-Command py -ErrorAction SilentlyContinue) {
    py -3 -I tests\check_perfect.py | Out-Null
    if ($LASTEXITCODE -ne 0) { $failed += 'check_perfect' }
} else {
    Write-Warning 'py (Python) not found: tests\check_perfect.py not run'
}
if ($failed) { throw "tests failed: $($failed -join ', ')" }

# 2. What goes in
$fileVersion = (Get-Item build\MishimaSparks.asi).VersionInfo.FileVersion
if ($fileVersion -ne $version) { throw "MishimaSparks.asi says $fileVersion, src\version.h ${version}: build again" }
if (-not (Select-String -Path release\README.txt -SimpleMatch "MishimaSparks $version" -Quiet)) {
    throw "release\README.txt does not name MishimaSparks $version"
}
if (-not (Select-String -Path release\CHANGELOG.txt -SimpleMatch "$version (" -Quiet)) {
    throw "release\CHANGELOG.txt has no entry for $version"
}
if ((Get-FileHash $loader).Hash -ne $loaderSha) { throw "$loader is not the official Ultimate ASI Loader 9.7.0" }

# 3. The folder, then the zip (entries with / so every unzip tool reads them)
$dist = Join-Path $PSScriptRoot "dist\$name"
$zipPath = Join-Path $PSScriptRoot "dist\$name.zip"
if (Test-Path $dist) { Remove-Item -Recurse -Force $dist }
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
New-Item -ItemType Directory -Force "$dist\Win64" | Out-Null
Copy-Item build\MishimaSparks.asi, $loader "$dist\Win64\"
& .\build\default_ini.exe "$dist\Win64\MishimaSparks.ini" | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'default_ini.exe could not write MishimaSparks.ini' }
function Copy-Text($from, $to) {  # Windows line ends, for Notepad
    $text = [IO.File]::ReadAllText((Resolve-Path $from)) -replace "`r`n", "`n" -replace "`n", "`r`n"
    [IO.File]::WriteAllText($to, $text, (New-Object Text.UTF8Encoding $false))
}
Copy-Text release\README.txt "$dist\README.txt"
Copy-Text release\CHANGELOG.txt "$dist\CHANGELOG.txt"
Copy-Text release\THIRD_PARTY_NOTICES.txt "$dist\THIRD_PARTY_NOTICES.txt"
Copy-Text ..\LICENSE "$dist\LICENSE.txt"

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = [IO.Compression.ZipFile]::Open($zipPath, 'Create')
try {
    foreach ($f in Get-ChildItem $dist -Recurse -File) {
        $entry = $name + '/' + $f.FullName.Substring($dist.Length + 1).Replace('\', '/')
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f.FullName, $entry, 'Optimal') | Out-Null
    }
} finally {
    $zip.Dispose()
}
Copy-Item build\MishimaSparks.pdb "dist\$name.pdb"  # symbols for crash reports, not in the zip

# 4. Hashes
$lines = foreach ($f in @(Get-ChildItem $dist -Recurse -File) + @(Get-Item $zipPath)) {
    '{0}  {1}' -f (Get-FileHash $f.FullName).Hash.ToLower(), $f.FullName.Substring($PSScriptRoot.Length + 1)
}
$lines | Set-Content -Encoding ascii "dist\$name.sha256.txt"
$lines
"built $zipPath"
