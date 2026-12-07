"""Exercise the Less game and capture real deterministic software-rendered frames."""
from pathlib import Path
import binascii
import struct
import subprocess
import sys
import tempfile
import zlib

root = Path(__file__).resolve().parents[1]
compiler = Path(sys.argv[1]).resolve()

def run(*args, cwd=None):
    return subprocess.run(list(map(str,args)), cwd=cwd, capture_output=True,
                          text=True, encoding='utf-8', timeout=180)

def check(result):
    if result.returncode:
        raise AssertionError(result.stdout + result.stderr)

def png_from_ppm(source, target, scale=1):
    # Decode the game's own PPM without Pillow or an external screenshot utility.
    # PNG conversion only repackages pixels; no game image is mocked by this test.
    kind, dimensions, maximum, rgb = source.read_bytes().split(b'\n',3)
    width,height = map(int,dimensions.split())
    assert kind == b'P6' and maximum == b'255'
    assert (width,height) == (320,200) and len(rgb) == width*height*3
    assert len({rgb[i:i+3] for i in range(0,len(rgb),3)}) > 150
    rows=[]
    for y in range(height):
        row=b''.join(rgb[(y*width+x)*3:(y*width+x+1)*3]*scale for x in range(width))
        rows.extend([b'\0'+row]*scale)
    def chunk(tag,data):
        return struct.pack('>I',len(data))+tag+data+struct.pack('>I',binascii.crc32(tag+data)&0xffffffff)
    target.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',width*scale,height*scale,8,2,0,0,0))+
                       chunk(b'IDAT',zlib.compress(b''.join(rows)))+chunk(b'IEND',b''))

with tempfile.TemporaryDirectory(prefix='less doom ') as folder:
    folder=Path(folder)
    includes=['-I',root/'examples','-I',root/'library']
    result=run(compiler,'test',root/'examples/doom/tests.les',*includes,'-o',folder/'tests.exe')
    check(result)
    assert '25/25 tests passed' in result.stdout,result.stdout
    print(result.stdout,flush=True)
    game=folder/'game.exe'
    check(run(compiler,root/'examples/doom/main.les',*includes,'-o',game))
    help_result=run(game,'--help',cwd=folder)
    check(help_result);assert 'WASD' in help_result.stdout and 'Escape' in help_result.stdout
    for invalid in ('--unknown','--capture','--fire'):
        assert run(game,invalid,cwd=folder).returncode==2
    first=folder/'first.ppm'; second=folder/'second.ppm'; firing=folder/'firing.ppm'
    for target in (first,second):
        result=run(game,'--smoke','--capture',target,cwd=folder)
        check(result)
        assert '6 frames, 9 actors' in result.stdout,result.stdout
    assert first.read_bytes()==second.read_bytes(),'headless rendering must be deterministic'
    check(run(game,'--smoke','--fire','--capture',firing,cwd=folder))
    assert first.read_bytes()!=firing.read_bytes(),'shooting must alter the rendered scene'
    png_from_ppm(first,compiler.parent/'doom-preview.png',3)
    png_from_ppm(firing,compiler.parent/'doom-firing.png',3)
    # Screenshot errors are ordinary game errors, not successful silent saves.
    failed=run(game,'--smoke','--capture',folder/'missing'/'cannot-write.ppm',cwd=folder)
    assert failed.returncode==1 and 'Could not save capture' in failed.stdout
    print('PASS deterministic captures, live frame differences, native window smoke, capture failure',flush=True)
