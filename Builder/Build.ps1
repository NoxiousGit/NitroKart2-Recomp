$ErrorActionPreference = 'Stop'
$compiler = Join-Path $env:WINDIR 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
$options = @('/nologo','/target:winexe','/platform:x64','/optimize+','/codepage:65001',
    '/out:NitroKart2-Recomp-Builder.exe','/win32manifest:Builder.manifest',
    '/resource:aot/ExportObjectPcode.java,ExportObjectPcode.java',
    '/resource:native/world_catalog.py,world_catalog.py')
$references = @('/reference:System.dll','/reference:System.Core.dll','/reference:System.Drawing.dll','/reference:System.Windows.Forms.dll','/reference:System.Xml.dll','/reference:System.Net.Http.dll','/reference:System.Web.Extensions.dll','/reference:System.IO.Compression.dll','/reference:System.IO.Compression.FileSystem.dll')
$files = @('AndroidJava.cs','AndroidPlan.cs','Apk.cs','BinaryRanges.cs','Core.cs','Game.cs','LauncherLogo.cs','MainForm.cs','NativeHost.cs','PipelineTools.cs','Program.cs','Standard.cs','ZipDirectory.cs','PortablePipelines.cs','DependencyProfiles.cs','portable/AndroidBuild.cs','portable/ToolCache.cs','portable/ToolSession.cs') | ForEach-Object { Join-Path $PSScriptRoot $_ }
Push-Location $PSScriptRoot
try {
    & $compiler @options @references @files
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
} finally { Pop-Location }
