# SPDX-License-Identifier: GPL-3.0-or-later
# Builds OpenN3Field-Android.apk (Android 8.0+ / API 26+, USB-AOA Plug & Play + iPhone/Browser Wi-Fi Relay)
# directly using Android SDK build-tools and JDK (no Gradle download required).
param(
    [string]$SdkRoot = "$env:LOCALAPPDATA\Android\Sdk",
    [string]$BuildTools = "",
    [string]$Platform = "",
    [string]$JavaBin = "",
    [string]$OutputApk = "",
    [string]$Serial = "",
    [switch]$Install
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$OutDir = Join-Path $Root "build"
$ObjDir = Join-Path $OutDir "classes"
$ResFlat = Join-Path $OutDir "res_flat"
if (Test-Path $OutDir) { Remove-Item $OutDir -Recurse -Force }
New-Item -ItemType Directory -Path $ObjDir -Force | Out-Null
New-Item -ItemType Directory -Path $ResFlat -Force | Out-Null

# Auto-detect Android SDK build-tools and platform if not explicitly passed
if (-not $BuildTools) {
    $btParent = Join-Path $SdkRoot "build-tools"
    if (-not (Test-Path $btParent)) { throw "Android SDK build-tools not found under $btParent" }
    $latestBt = Get-ChildItem $btParent -Directory | Sort-Object Name -Descending | Select-Object -First 1
    if (-not $latestBt) { throw "No build-tools version found in $btParent" }
    $BuildTools = $latestBt.Name
}
if (-not $Platform) {
    $plParent = Join-Path $SdkRoot "platforms"
    if (-not (Test-Path $plParent)) { throw "Android SDK platforms not found under $plParent" }
    $latestPl = Get-ChildItem $plParent -Directory | Sort-Object Name -Descending | Select-Object -First 1
    if (-not $latestPl) { throw "No Android platform found in $plParent" }
    $Platform = $latestPl.Name
}

# Auto-detect JDK (JAVA_HOME -> PATH -> common Windows install locations)
if (-not $JavaBin) {
    if ($env:JAVA_HOME -and (Test-Path (Join-Path $env:JAVA_HOME "bin\javac.exe"))) {
        $JavaBin = Join-Path $env:JAVA_HOME "bin"
    } elseif (Get-Command javac.exe -ErrorAction SilentlyContinue) {
        $JavaBin = Split-Path -Parent (Get-Command javac.exe).Source
    } else {
        $jdk = Get-ChildItem "C:\Program Files\Microsoft\jdk-*","C:\Program Files\Eclipse Adoptium\jdk-*","C:\Program Files\Java\jdk-*" -Directory -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending | Select-Object -First 1
        if ($jdk -and (Test-Path (Join-Path $jdk.FullName "bin\javac.exe"))) {
            $JavaBin = Join-Path $jdk.FullName "bin"
        }
    }
}
if (-not $JavaBin -or -not (Test-Path (Join-Path $JavaBin "javac.exe"))) {
    throw "JDK not found. Set JAVA_HOME or pass -JavaBin <path-to-jdk\bin>."
}

$BtDir = Join-Path $SdkRoot "build-tools\$BuildTools"
$AndroidJar = Join-Path $SdkRoot "platforms\$Platform\android.jar"
$Aapt2 = Join-Path $BtDir "aapt2.exe"
$D8Jar = Join-Path $BtDir "lib\d8.jar"
$Zipalign = Join-Path $BtDir "zipalign.exe"
$ApksignerJar = Join-Path $BtDir "lib\apksigner.jar"
$Java = Join-Path $JavaBin "java.exe"
$Keytool = Join-Path $JavaBin "keytool.exe"
$Javac = Join-Path $JavaBin "javac.exe"

Write-Host "Using build-tools=$BuildTools, platform=$Platform, jdk=$JavaBin"
Write-Host "1. Compiling resources & linking manifest with aapt2..."
$ResDir = Join-Path $Root "res"
$CompiledRes = @()
if (Test-Path $ResDir) {
    $ResZip = Join-Path $OutDir "res.zip"
    & $Aapt2 compile --dir $ResDir -o $ResZip
    if ($LASTEXITCODE -ne 0) { throw "aapt2 compile failed" }
    $CompiledRes = @($ResZip)
}
$UnsignedApk = Join-Path $OutDir "unsigned.apk"
& $Aapt2 link --manifest (Join-Path $Root "AndroidManifest.xml") -I $AndroidJar -o $UnsignedApk --min-sdk-version 26 --target-sdk-version 34 @CompiledRes
if ($LASTEXITCODE -ne 0) { throw "aapt2 link failed" }

Write-Host "2. Compiling Java 8 bytecode..."
$JavaSources = @(Get-ChildItem (Join-Path $Root "src") -Recurse -Filter "*.java" | ForEach-Object { $_.FullName })
& $Javac -source 1.8 -target 1.8 -classpath $AndroidJar -d $ObjDir @JavaSources
if ($LASTEXITCODE -ne 0) { throw "javac failed" }

Write-Host "3. Dexing with d8..."
$ClassFiles = @(Get-ChildItem $ObjDir -Recurse -Filter "*.class" | ForEach-Object { $_.FullName })
& $Java -Xmx512m -cp $D8Jar com.android.tools.r8.D8 --min-api 26 --lib $AndroidJar --output $OutDir @ClassFiles
if ($LASTEXITCODE -ne 0) { throw "d8 failed" }

Write-Host "4. Packing classes.dex into APK..."
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open($UnsignedApk, [System.IO.Compression.ZipArchiveMode]::Update)
try {
    $dexPath = Join-Path $OutDir "classes.dex"
    [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $dexPath, "classes.dex", [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
} finally {
    $zip.Dispose()
}

Write-Host "5. Aligning & signing APK..."
$AlignedApk = Join-Path $OutDir "aligned.apk"
& $Zipalign -f 4 $UnsignedApk $AlignedApk
if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }

$Keystore = Join-Path $Root "debug.keystore"
if (-not (Test-Path $Keystore)) {
    & $Keytool -genkey -v -keystore $Keystore -storepass android -alias androiddebugkey -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=OpenN3Field,O=OpenN3Display,C=DE"
    if ($LASTEXITCODE -ne 0) { throw "keytool failed" }
}
$FinalApk = if ($OutputApk) { $OutputApk } else { Join-Path $Root "OpenN3Field-Android.apk" }
& $Java -jar $ApksignerJar sign --ks $Keystore --ks-pass pass:android --key-pass pass:android --v4-signing-enabled false --out $FinalApk $AlignedApk
if ($LASTEXITCODE -ne 0) { throw "apksigner failed" }

Write-Host "Built APK: $FinalApk ($((Get-Item $FinalApk).Length) bytes)"
if ($Install) {
    $Adb = Join-Path $SdkRoot "platform-tools\adb.exe"
    $adbArgs = @()
    if ($Serial) { $adbArgs += @("-s", $Serial) }
    $adbArgs += @("install", "-r", $FinalApk)
    & $Adb @adbArgs
    if ($LASTEXITCODE -ne 0) { throw "adb install failed" }
    Write-Host "Installed OpenN3Field onto Android device!"
}
