"""Package the native sender and the local Android SDK Platform-Tools for Windows."""
import hashlib, os, subprocess, shutil
from pathlib import Path
os.chdir(Path(__file__).resolve().parents[1])
work=Path('build/winsetup')
work.mkdir(exist_ok=True,parents=True)
out=Path('dist/FrameUVCSetup-1.0.0-rc1.exe')
out.parent.mkdir(exist_ok=True)
files={}
# Use the local Android SDK Platform-Tools distribution, including its notices.
adb=Path(os.environ.get("ADB_DIR") or Path(shutil.which("adb.exe") or "adb.exe").parent)
for name in ["adb.exe","AdbWinApi.dll","AdbWinUsbApi.dll","libwinpthread-1.dll","NOTICE.txt"]:
    if name=="libwinpthread-1.dll" and not (adb/name).exists():continue
    files["ADB_NOTICE.txt" if name=="NOTICE.txt" else name]=(adb/name).read_bytes()
for name in ['manage.sh','usb-rule.sh']:
    files[name]=Path('setup',name).read_bytes().replace(b'\r\n',b'\n')
files['sender']=Path('build/frame-uvc').read_bytes()
assert files['sender'][:4]==b'\x7fELF' and files['sender'][18:20]==b'\xb7\x00'
lines=[]
opts=[]
for name,data in files.items():
    f=work/name
    f.write_bytes(data)
    opts.append('/resource:'+str(f)+','+name)
    lines.append('{"'+name+'","'+hashlib.sha256(data).hexdigest()+'"},')
source=work/'Payload.cs'
source.write_text('using System.Collections.Generic; internal static class Payload {internal static readonly Dictionary<string,string> Files=new Dictionary<string,string>{'+''.join(lines)+'};}')
csc=Path(os.environ['WINDIR'])/'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
subprocess.run([csc,'/nologo','/target:winexe','/platform:x64','/optimize+','/codepage:65001',
                '/out:'+str(out),'/win32manifest:'+str(Path('setup/setup.manifest')),'/r:System.Drawing.dll',
                '/r:System.Windows.Forms.dll',*opts,source,Path('setup/Setup.cs')],check=True)
test=work/'test-setup.exe'
subprocess.run([csc,'/nologo','/target:exe','/main:TestSetup','/define:SETUP_TEST','/platform:x64',
                '/codepage:65001','/out:'+str(test),'/r:System.Drawing.dll','/r:System.Windows.Forms.dll',
                *opts,source,Path('setup/Setup.cs'),Path('setup/TestSetup.cs')],check=True)
subprocess.run([test.resolve()],check=True,timeout=30)
print(out, out.stat().st_size)
subprocess.run([out.resolve(),'--check'],cwd=work,check=True,timeout=30)
(out.with_suffix('.exe.sha256')).write_bytes((hashlib.sha256(out.read_bytes()).hexdigest()+'  '+out.name+'\n').encode())
