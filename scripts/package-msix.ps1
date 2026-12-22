# Build an unsigned Microsoft Store package with the reserved Scalar identity.
[CmdletBinding()]
param(
    [string]$BuildDirectory = 'build',
    [string]$QtPrefix = 'C:\Qt\6.8.2\msvc2022_64',
    [string]$PythonExecutable = '',
    [string]$QpdfRoot = '',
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
    Where-Object {
        (Test-Path -LiteralPath $_) -and
        (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $_) 'makepri.exe'))
    } | Select-Object -First 1
if (-not $makeAppx) { throw 'Install the Windows SDK with MakeAppx.exe and MakePri.exe before packaging.' }
$makePri = Join-Path (Split-Path -Parent $makeAppx) 'makepri.exe'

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
    $configureArgs = @('-S',$rootDir,'-B',$buildDir,"-DCMAKE_PREFIX_PATH=$QtPrefix","-DPython3_EXECUTABLE=$PythonExecutable",'-DSCALAR_PREPARE_MATH=OFF')
    if ($QpdfRoot) { $configureArgs += "-DSCALAR_QPDF_ROOT=$([IO.Path]::GetFullPath($QpdfRoot))" }
    Invoke-Checked 'cmake' $configureArgs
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

$manifest = (Get-Content -LiteralPath (Join-Path $rootDir 'packaging\msix\AppxManifest.xml.in') -Raw -Encoding UTF8).Replace('@SCALAR_MSIX_VERSION@',$packageVersion)
[xml]$xml = $manifest
if ($xml.Package.Identity.Name -cne 'jefersonapps.Scalar' -or
    $xml.Package.Identity.Publisher -cne 'CN=247A3B40-F609-4443-9791-6DB01749806F' -or
    $xml.Package.Properties.PublisherDisplayName -cne 'jefersonapps') { throw 'The package identity does not match Partner Center.' }
[IO.File]::WriteAllText((Join-Path $stage 'AppxManifest.xml'),$manifest,[Text.UTF8Encoding]::new($false))

Add-Type -AssemblyName System.Drawing
function Write-IconAsset {
    param([Drawing.Image]$Source, [string]$Path, [int]$Side, [double]$Padding)
    $bitmap = [Drawing.Bitmap]::new($Side, $Side)
    $graphics = [Drawing.Graphics]::FromImage($bitmap)
    $sampling = [Drawing.Imaging.ImageAttributes]::new()
    try {
        $graphics.Clear([Drawing.Color]::Transparent)
        $graphics.CompositingMode = [Drawing.Drawing2D.CompositingMode]::SourceCopy
        $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $graphics.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
        $sampling.SetWrapMode([Drawing.Drawing2D.WrapMode]::TileFlipXY)
        $inset = [int][Math]::Round($Side * $Padding)
        $bounds = [Drawing.Rectangle]::new($inset, $inset, $Side - 2 * $inset, $Side - 2 * $inset)
        $graphics.DrawImage($Source, $bounds, 0, 0, $Source.Width, $Source.Height, [Drawing.GraphicsUnit]::Pixel, $sampling)
        $bitmap.Save($Path, [Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $sampling.Dispose()
        $graphics.Dispose()
        $bitmap.Dispose()
    }
}

$assets = Join-Path $stage 'Assets'
New-Item -ItemType Directory -Path $assets -Force | Out-Null
$source = [Drawing.Image]::FromFile((Join-Path $rootDir 'icon.png'))
try {
    foreach ($asset in @(@('StoreLogo',50),@('Square44x44Logo',44),@('Square150x150Logo',150))) {
        $name, $baseSize = $asset
        Write-IconAsset $source (Join-Path $assets "$name.png") $baseSize .08
        foreach ($scale in 100,125,150,200,250,300,400) {
            $side = [int][Math]::Round($baseSize * $scale / 100, [MidpointRounding]::AwayFromZero)
            Write-IconAsset $source (Join-Path $assets "$name.scale-$scale.png") $side .08
        }
    }
    # The artwork is already transparent outside the logo. The taskbar and
    # Start can use these exact sizes without adding a background plate.
    foreach ($side in 16,20,24,30,32,36,40,44,48,60,64,72,80,96,256) {
        foreach ($suffix in '', '_altform-unplated', '_altform-lightunplated') {
            Write-IconAsset $source (Join-Path $assets "Square44x44Logo.targetsize-${side}$suffix.png") $side 0
        }
    }
} finally { $source.Dispose() }

# Index from the package root. Starting at Assets strips that directory
# from the resource keys, breaking the paths referenced by the manifest.
$priRoot = "$stage.priroot"
New-Item -ItemType Directory -Path $priRoot | Out-Null
Copy-Item -LiteralPath $assets -Destination $priRoot -Recurse
Copy-Item -LiteralPath (Join-Path $rootDir 'packaging\msix\Strings') -Destination $priRoot -Recurse
$priConfig = "$stage.priconfig.xml"
Invoke-Checked $makePri @('createconfig','/cf',$priConfig,'/dq','en-US')
[xml]$priOptions = Get-Content -LiteralPath $priConfig -Raw
$priOptions.resources.index.SetAttribute('startIndexAt','\')
$priOptions.resources.RemoveChild($priOptions.resources.packaging) | Out-Null
$priOptions.Save($priConfig)
Invoke-Checked $makePri @('new','/pr',$priRoot,'/cf',$priConfig,'/mn',(Join-Path $stage 'AppxManifest.xml'),
    '/of',(Join-Path $stage 'resources.pri'))

# Verify shell lookup keys and the actual qualifier-to-file mappings.
$dump = "$stage.pridump.xml"
Invoke-Checked $makePri @('dump','/if',(Join-Path $stage 'resources.pri'),'/of',$dump)
[xml]$index = Get-Content -LiteralPath $dump -Raw -Encoding UTF8
$visual = $xml.Package.Applications.Application.VisualElements
if ($visual.BackgroundColor -ne 'transparent') { throw 'Expected a transparent app background.' }
foreach ($logo in $xml.Package.Properties.Logo,$visual.Square44x44Logo,$visual.Square150x150Logo) {
    $uri = "ms-resource://$($xml.Package.Identity.Name)/Files/$($logo.Replace('\','/'))"
    $resource = $index.SelectSingleNode("//NamedResource[@uri='$uri']")
    if (!$resource) { throw "Missing manifest icon in PRI: $uri" }
    $stem = $logo.Substring(0,$logo.Length - 4)
    $variants = @{ '' = $logo }
    foreach ($scale in 100,125,150,200,250,300,400) {
        $variants["Scale-$scale"] = "$stem.scale-$scale.png"
    }
    if ($logo -eq $visual.Square44x44Logo) {
        foreach ($size in 16,20,24,30,32,36,40,48,60,64,72,80,96,256) {
            $variants["TargetSize-$size"] = "$stem.targetsize-$size.png"
            foreach ($form in 'unplated','lightunplated') {
                $variants["TargetSize-$size, AlternateForm-$form"] = "$stem.targetsize-$($size)_altform-$form.png"
            }
        }
    }
    foreach ($candidate in $resource.Candidate) {
        $key = [string]$candidate.qualifiers
        if ($variants[$key] -ceq $candidate.Value -and (Test-Path -LiteralPath (Join-Path $stage $candidate.Value))) {
            $variants.Remove($key)
        }
    }
    if ($variants.Count) { throw "Missing or misindexed icons: $($variants.Values -join ', ')" }
}

$package = Join-Path $outputDir "Scalar-$version-x64.msix"
# Keep MakeAppx's manifest and content validation enabled; no /nv switch.
Invoke-Checked $makeAppx @('pack','/d',$stage,'/p',$package,'/o')
$checksum = (Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText("$package.sha256","$checksum  $([IO.Path]::GetFileName($package))`n")
Write-Host "Store package: $package" -ForegroundColor Green
Write-Host "Identity: jefersonapps.Scalar | Version: $packageVersion | x64"
Write-Host 'Unsigned for Store submission. This command does not install or publish the app.'
