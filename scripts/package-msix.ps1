# Build an unsigned Microsoft Store package with the reserved Scalar identity.
[CmdletBinding()]
param(
    [string]$BuildDirectory = 'build',
    [string]$QtPrefix = 'C:\Qt\6.8.2\msvc2022_64',
    [string]$PythonExecutable = '',
    [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'
$rootDir = Split-Path -Parent $PSScriptRoot
$buildDir = if ([IO.Path]::IsPathRooted($BuildDirectory)) {
    [IO.Path]::GetFullPath($BuildDirectory)
} else { [IO.Path]::GetFullPath((Join-Path $rootDir $BuildDirectory)) }

function Invoke-Checked {
    param([string]$Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}

$sdkRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
$makeAppx = Get-ChildItem -LiteralPath $sdkRoot -Directory |
    Where-Object { $_.Name -match '^10\.0\.\d+\.0$' } |
    Sort-Object { [version]$_.Name } -Descending |
    ForEach-Object { Join-Path $_.FullName 'x64\makeappx.exe' } |
    Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $makeAppx) { throw 'Install the Windows SDK with MakeAppx.exe before packaging.' }

if (-not $PythonExecutable) {
    $PythonExecutable = @(
        (Join-Path $env:LOCALAPPDATA 'Python\pythoncore-3.14-64\python.exe'),
        (Get-Command python.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
    ) | Where-Object { $_ -and $_ -notmatch 'Microsoft\\WindowsApps' -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
}
if (-not $PythonExecutable) { throw 'Provide -PythonExecutable with the path to Python 3.12 or later.' }
$PythonExecutable = $PythonExecutable.Replace('\','/')

$projectText = Get-Content -LiteralPath (Join-Path $rootDir 'CMakeLists.txt') -Raw
if ($projectText -notmatch 'project\(Scalar VERSION (\d+\.\d+\.\d+)') { throw 'Cannot read the project version.' }
$version = $Matches[1]
$packageVersion = "$version.0"
$packageRoot = Join-Path $rootDir 'build-store'
$stage = Join-Path $packageRoot ('staging-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
$outputDir = Join-Path $packageRoot 'packages'
# Each run gets a new staging directory. Never remove a user's install/build.
New-Item -ItemType Directory -Path $stage,$outputDir -Force | Out-Null

if (-not $SkipBuild) {
    Invoke-Checked 'cmake' @('-S',$rootDir,'-B',$buildDir,"-DCMAKE_PREFIX_PATH=$QtPrefix","-DPython3_EXECUTABLE=$PythonExecutable",'-DSCALAR_PREPARE_MATH=OFF')
    Invoke-Checked 'cmake' @('--build',$buildDir,'--config','Release','--target','scalar','--parallel','4')
}
# InstallMath and InstallWindowsQt prepare the same complete offline payload
# used by the existing NSIS installer, including app-local C++ runtimes.
Invoke-Checked 'cmake' @('--install',$buildDir,'--config','Release','--prefix',$stage)

$required = @('bin\scalar.exe','bin\Qt6Core.dll','bin\platforms\qwindows.dll',
    'bin\sqldrivers\qsqlite.dll','bin\vcruntime140.dll','bin\msvcp140.dll',
    'share\scalar\math\node.exe','share\scalar\math\tex-svg.cjs',
    'share\scalar\math\node_modules\mathjax-full\js\mathjax.js')
foreach ($file in $required) {
    if (-not (Test-Path -LiteralPath (Join-Path $stage $file))) { throw "Missing package dependency: $file" }
}

$manifest = (Get-Content -LiteralPath (Join-Path $rootDir 'packaging\msix\AppxManifest.xml.in') -Raw).Replace('@SCALAR_MSIX_VERSION@',$packageVersion)
[xml]$xml = $manifest
if ($xml.Package.Identity.Name -cne 'jefersonapps.Scalar' -or
    $xml.Package.Identity.Publisher -cne 'CN=247A3B40-F609-4443-9791-6DB01749806F' -or
    $xml.Package.Properties.PublisherDisplayName -cne 'jefersonapps') { throw 'The package identity does not match Partner Center.' }
[IO.File]::WriteAllText((Join-Path $stage 'AppxManifest.xml'),$manifest,[Text.UTF8Encoding]::new($false))

Add-Type -AssemblyName System.Drawing
$assets = Join-Path $stage 'Assets'
New-Item -ItemType Directory -Path $assets -Force | Out-Null
$source = [Drawing.Image]::FromFile((Join-Path $rootDir 'icon.png'))
try {
    foreach ($asset in @(@('StoreLogo',50),@('Square44x44Logo',44),@('Square150x150Logo',150))) {
        $side = [int]$asset[1]
        $bitmap = [Drawing.Bitmap]::new($side,$side)
        $graphics = [Drawing.Graphics]::FromImage($bitmap)
        try {
            $graphics.Clear([Drawing.Color]::Transparent)
            $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $inset = [int][Math]::Round($side * .08)
            $graphics.DrawImage($source,$inset,$inset,$side-2*$inset,$side-2*$inset)
            $bitmap.Save((Join-Path $assets ($asset[0]+'.png')),[Drawing.Imaging.ImageFormat]::Png)
        } finally { $graphics.Dispose();$bitmap.Dispose() }
    }
} finally { $source.Dispose() }

$package = Join-Path $outputDir "Scalar-$version-x64.msix"
# Keep MakeAppx's manifest and content validation enabled; no /nv switch.
Invoke-Checked $makeAppx @('pack','/d',$stage,'/p',$package,'/o')
$checksum = (Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText("$package.sha256","$checksum  $([IO.Path]::GetFileName($package))`n")
Write-Host "Store package: $package" -ForegroundColor Green
Write-Host "Identity: jefersonapps.Scalar | Version: $packageVersion | x64"
Write-Host 'Unsigned for Store submission. This command does not install or publish the app.'
