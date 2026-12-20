#!/usr/bin/env python3
"""Build a portable Windows compatibility preview using the original Win32 game client."""
import argparse,hashlib,json,shutil,subprocess,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);a=p.parse_args();out=a.out.resolve();out.mkdir(parents=True,exist_ok=True)
stage=out/'CombatArms-Windows-Preview';stage.mkdir(exist_ok=False)
subprocess.run(['cp','-cR',str(root/'MacPort/Client'),str(stage/'Client')],check=True)
client=stage/'Client'
for path in list(client.rglob('*')):
 if not path.is_file() and not path.is_symlink():continue
 rel=path.relative_to(client);low=str(rel).lower()
 private=(low.startswith(('log/','screenshots/','dist/')) or low.startswith('profiles/') and path.suffix.lower()=='.txt' or low.endswith(('_blacklist.txt','_data.dat')) or path.suffix.lower() in ('.log','.bak') or path.name=='.DS_Store')
 if private or path.is_symlink():path.unlink()
(client/'CombatArms.cfg').write_bytes(b'[Connection]\r\nAuthIP=127.0.0.1\r\nAuthPort=10002\r\n')
(client/'start.bat').unlink(missing_ok=True)
(stage/'Server').mkdir();shutil.copy2(root/'windows/build/cae-lobby.exe',stage/'Server/cae-lobby.exe')
shutil.copytree(root/'MacPort/cae-lobby/data',stage/'Server/data')
shutil.copy2(root/'windows/build/CombatArms.exe',stage/'CombatArms.exe')
(stage/'BASLAT.bat').write_bytes(b'@echo off\r\ncd /d "%~dp0"\r\nstart "" "%~dp0CombatArms.exe"\r\n')
readme='''Combat Arms - Windows uyumluluk onizlemesi

Windows 10/11 x64. ZIP'in tamamini yazilabilir bir klasore cikartin.
CombatArms.exe dosyasini acin. Hesap: admin / admin.
Karakter ilk giriste olusturulur. Kayitlar Saves klasorundedir.
Klasoru tasirken Saves klasorunu da tasiyin.
Sunucu yerel 127.0.0.1 adresini kullanir; yonetici izni gerekmez.

Bu pakette yeni Windows launcher ve guncel lobi/market sunucusu vardir.
Oyun istemcisi depodaki orijinal Windows istemcisidir.
Mac'e eklenen TAG botlari, yakin dovus dengesi, bot editoru, ekipman
presetleri ve yukleme ekraninda Space ziplama bu Windows istemcisine
HENUZ TASINMADI. Bu paket Mac surumunun ozellik esdegeri degildir.

Windows donaniminda grafik/oyun testi tamamlanmadan final surum sayilmaz.
Yerel sunucu hatalarinda Saves/lobby.log dosyasina bakin.
'''
(stage/'OKU-BENI.txt').write_text(readme,encoding='utf-8')
manifest={'kind':'windows-compatibility-preview','game_client':'original Win32, native macOS gameplay/UI changes not ported','files':{}}
for path in stage.rglob('*'):
 if path.is_file() and path.suffix.lower() in ('.exe','.dll','.lto','.fxd'):manifest['files'][str(path.relative_to(stage))]=hashlib.sha256(path.read_bytes()).hexdigest()
(stage/'manifest.json').write_text(json.dumps(manifest,indent=2))
archive=out/(stage.name+'.zip')
with zipfile.ZipFile(archive,'w',zipfile.ZIP_STORED,allowZip64=True) as z:
 for path in stage.rglob('*'):
  if path.is_file():z.write(path,str(Path(stage.name)/path.relative_to(stage)))
print(archive,archive.stat().st_size,flush=True)
print('SHA256',hashlib.file_digest(archive.open('rb'),'sha256').hexdigest() if hasattr(hashlib,'file_digest') else 'see manifest.json',flush=True)
