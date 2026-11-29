"""Build the small EutherPort installer from an existing local Worms 0.13 build."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
from PIL import Image
from make_recipe import prepare

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('game_build', type=Path, help='directory containing the reference game PKG and app0')
args = parser.parse_args()
game = args.game_build.resolve()
sdk = Path(os.environ.get('OO_PS4_TOOLCHAIN','/opt/openorbis/OpenOrbis/PS4Toolchain'))
out = root/'build-ps4'
stage = out/'worms-app'
tool = sdk/'bin/linux/PkgTool.Core'
env = dict(os.environ, OO_PS4_TOOLCHAIN=str(sdk), DOTNET_BUNDLE_EXTRACT_BASE_DIR=str(out/'dotnet-cache'))
def run(*args):
    subprocess.run(args,check=True,cwd=stage,env=env)

if not (stage/'eboot.bin').is_file():
    parser.error('Build the worms_installer OpenOrbis target first')
prepare(next(game.glob('IV0000-WRMS02332_00-*.pkg')),game/'app0',stage/'worms.recipe')
(stage/'sce_sys/about').mkdir(parents=True,exist_ok=True)
icon = game/'app0/sce_sys/icon0.png'
shutil.copyfile(icon,stage/'sce_sys/icon0.png')
shutil.copyfile(sdk/'samples/SDL2/sce_sys/about/right.sprx',stage/'sce_sys/about/right.sprx')
shutil.copyfile(root/'worms/site.html',stage/'site.html')
(stage/'worms.bgra').write_bytes(Image.open(icon).convert('RGBA').resize((192,192),Image.Resampling.LANCZOS).tobytes('raw','BGRA'))
cid = 'IV0000-EPRT02332_00-WORMSINSTALL0001'
sfo = 'sce_sys/param.sfo'
run(tool,'sfo_new',sfo)
for key,value in dict(APP_TYPE=1,ATTRIBUTE=0,DOWNLOAD_DATA_SIZE=0,SYSTEM_VER=0,
                      APP_VER='0.01',CATEGORY='gd',CONTENT_ID=cid,TITLE='EutherPort · Worms Installer',
                      TITLE_ID='EPRT02332',VERSION='0.01').items():
    integer=isinstance(value,int)
    limit=dict(CONTENT_ID=48,TITLE=128,TITLE_ID=12,CATEGORY=4).get(key,8)
    run(tool,'sfo_setentry',sfo,key,'--type','Integer' if integer else 'Utf8',
        '--maxsize',str(4 if integer else limit),'--value',str(value))
files=['eboot.bin','worms.recipe','worms.bgra','site.html',sfo,'sce_sys/icon0.png','sce_sys/about/right.sprx',
       'sce_module/libc.prx','sce_module/libSceFios2.prx']
run(sdk/'bin/linux/create-gp4','-out','installer.gp4','--content-id='+cid,'--files',' '.join(files))
run(tool,'pkg_build','installer.gp4',str(out))
pkg=out/(cid+'.pkg')
with pkg.open('rb') as f:
    print(pkg,pkg.stat().st_size,hashlib.file_digest(f,'sha256').hexdigest())
