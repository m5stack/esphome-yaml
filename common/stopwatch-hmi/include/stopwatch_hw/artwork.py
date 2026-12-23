"""Build LVGL 8 and Mooncake assets from a remote atlas and Google Fonts."""
import io
import wave
import json
from pathlib import Path
import zlib

from PIL import Image
from esphome import external_files
import esphome.config_validation as cv
from esphome.components.font import FONT_CACHE

ROOT = Path(__file__).parent

FONT_NAMES = ('ArcClockFont', 'LauncherTitleFont', 'StopwatchButtonFont', 'StopwatchElapsedFont', 'UiCommissioner108', 'UiMontserrat16', 'UiMontserrat24', 'UiMontserrat28', 'UiMontserrat36', 'g20', 'g24', 'g36', 'g43', 'g59')


def font_spec(name):
    spec = {cv.Required('size'): cv.int_range(min=1, max=120), cv.Required('glyphs'): cv.string_strict}
    if not name.startswith('g'):
        spec.update({cv.Required(k): cv.int_range(min=1, max=128) for k in ('height', 'ascender')})
    return cv.Schema(spec)


FONT_SCHEMA = cv.Schema({cv.Required(k): font_spec(k) for k in FONT_NAMES})


def stock_header(name, mode, image):
    width, height = image.size
    if mode == 'L':
        name += '_mask'
        values = image.getchannel('A').tobytes()
        include, bits = 'canvas', 8
        view = f'AlphaMaskAsset {name}{{{name}_pixels, {width}, {height}, {width}, 8}}'
    else:
        include = 'surface'
        if mode == 'RGBA':
            bits, fmt = 32, 'kArgb8888'
            values = ((a << 24) | ((r*a//255) << 16) | ((g*a//255) << 8) | (b*a//255)
                      for r,g,b,a in image.getdata())
        else:
            bits, fmt = 16, 'kRgb565Swapped'
            values = (int.from_bytes(rgb565(r,g,b), 'little') for r,g,b,a in image.getdata())
        view = (f'SurfaceView {name}{{{name}_pixels, {width}, {height}, {width*bits//8}, '
                f'mcui::render::PixelFormat::{fmt}}}')
    return (f'#pragma once\n#include <mooncake_ui/render/{include}.h>\nnamespace stopwatch_assets {{\n'
            f'inline constexpr uint{bits}_t {name}_pixels[] = {{'+','.join(map(str,values))+'};\n'
            f'inline constexpr mcui::render::{view};\n}}\n')


def rgb565(r,g,b):
    return ((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)).to_bytes(2, 'big')


def render_fonts(config, out, blob, header):
    faces = [FONT_CACHE[config[key]] for key in ('ui_font','fallback_font')]
    for name, spec in config['fonts'].items():
        size, chars = spec['size'], spec['glyphs']
        height, ascender = spec.get('height', 0), spec.get('ascender', 0)
        for face in faces:
            face.set_pixel_sizes(0, size)
        if name == 'g24' and config['chinese_glyphs']:
            # GB2312 level one for song titles and voice replies.
            chars += bytes.fromhex(''.join(f'{row:02x}{col:02x}' for row in range(176,216)
                                         for col in range(161,255))).decode('gb2312','ignore')
        bitmap = bytearray() if height else blob
        rows = []
        for ch in sorted(set(chars)):
            face = next((f for f in faces if f.get_char_index(ord(ch))), None)
            if face is None:
                raise ValueError(f'Missing glyph U+{ord(ch):04X} for {name}')
            face.load_char(ch)
            glyph = face.glyph
            buf = glyph.bitmap
            w,h = buf.width,buf.rows
            x,top,advance = glyph.bitmap_left,glyph.bitmap_top,(glyph.advance.x+32)//64
            pixels = bytes(buf.buffer)
            if height:
                row = [ord(ch),w,h,x,-top,advance,len(bitmap)]
                if w & 1:
                    pixels = b''.join(pixels[i:i+w]+b'\0' for i in range(0,len(pixels),w))
            else:
                row = [ord(ch),len(bitmap),advance,w,h,x,top-h]
            rows.append('{'+','.join(map(str,row))+'}')
            pixels += b'\0'
            bitmap.extend((a & 240) | (b >> 4) for a,b in zip(pixels[::2],pixels[1::2]))
        table = ',\n'.join(rows)
        if height:
            (out / (name+'.h')).write_text(
                '#pragma once\n#include <mooncake_ui/render/font.h>\n'
                f'inline constexpr mcui::render::Glyph {name}Glyphs[] = {{{table}}};\n'
                f'inline constexpr uint8_t {name}Bitmap[] = {{'+','.join(map(str,bitmap))+'};\n'
                f'inline constexpr mcui::render::BitmapFont {name}{{{height},{ascender},'
                f'mcui::render::FontBpp::k4Bit,{name}Glyphs,{len(rows)},{name}Bitmap,{len(bitmap)}}};\n', 'utf8')
        else:
            header.append(f'constexpr Glyph {name}[] = {{{table}}};')


def generate(config, out):
    out.mkdir(exist_ok=True,parents=True)
    sound = config['sound_url']
    wav = external_files.download_content(sound,external_files.compute_local_file_path('stopwatch',sound),timeout=90)
    with wave.open(io.BytesIO(wav)) as stream:
        if stream.getparams()[:3] != (1,2,44100):
            raise ValueError('Expected 44.1 kHz mono PCM16 startup sound')
        (out/'boot_sfx.bin').write_bytes(stream.readframes(stream.getnframes()))
    url = config['image_url']
    cached = external_files.compute_local_file_path('stopwatch',url)
    data = external_files.download_content(url,cached,timeout=90)
    atlas = Image.open(io.BytesIO(data)).convert('RGBA')
    frames = json.loads((ROOT / 'sprites.json').read_text('utf8'))
    blob = bytearray()
    ids, images = [], []
    (out / 'assets').mkdir(exist_ok=True, parents=True)
    for key,(x,y,w,h,fmt) in frames.items():
        if x+w > atlas.width or y+h > atlas.height:
            raise ValueError(f'Invalid dashboard atlas dimensions for {key}')
        image = atlas.crop((x,y,x+w,y+h))
        if fmt in ('RGB','RGBA','L'):
            (out / (key+'.h')).write_text(stock_header(key,fmt,image),'utf8')
            continue
        # LVGL 9 uses native RGB565 and a separate alpha plane, not LVGL 8 interleaving.
        if fmt == 'ALPHA_8BIT':
            raw = image.getchannel('A').tobytes()
            fmt = 'A8'
        else:
            raw = b''.join(rgb565(r,g,b)[::-1] for r,g,b,a in image.getdata())
            if fmt.endswith('ALPHA'):
                raw += image.getchannel('A').tobytes()
                fmt = 'RGB565A8'
            else:
                fmt = 'RGB565'
        packed = zlib.compress(raw,9)
        ids.append(key)
        images.append(f'{{{w},{h},LV_COLOR_FORMAT_{fmt},{len(blob)},{len(packed)},{len(raw)}}}')
        blob.extend(packed)
    header = ['namespace ui_data {','enum Id {'+','.join(ids)+',Count};',
              'constexpr Asset images[]={'+',\n'.join(images)+'};']
    render_fonts(config,out,blob,header)
    (out / 'assets/dashboard_data.h').write_text('\n'.join(header)+'\n}\n','utf8')
    (out / 'dashboard.bin').write_bytes(blob)
