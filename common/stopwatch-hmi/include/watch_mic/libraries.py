"""Resolve pinned vendor drivers without requiring a checkout or host SDK."""
from pathlib import Path
import hashlib
import json
import re
import shutil
import zipfile
from concurrent.futures import ThreadPoolExecutor
from esphome import external_files
from esphome.components import esp32

ROOT = Path(__file__).parent


def fetch(cache, name, url, digest):
    file = cache / (digest + '-' + name)
    if not file.exists():
        external_files.download_content(url, file, timeout=180, return_content=False)
    if hashlib.sha256(file.read_bytes()).hexdigest() != digest:
        raise ValueError(f'Unexpected checksum for {name}')
    return file


def unpack(archive, dest):
    with zipfile.ZipFile(archive) as z:
        for item in z.infolist():
            rel = item.filename.partition('/')[2]
            if dest.name == 'lvgl' and rel.startswith('Kconfig'):
                continue  # Use the factory compile definitions, not LVGL Kconfig defaults.
            if item.is_dir() or not rel.startswith(('src/','include/','third_party/','backends/',
                        'bmi','bmm','cmake/','CMakeLists.txt','Kconfig','lvgl.h','lv_conf_template.h','env_support/')):
                continue
            path = dest / rel
            if not path.resolve().is_relative_to(dest.resolve()):
                raise ValueError('Invalid archive path')
            path.parent.mkdir(exist_ok=True,parents=True)
            with z.open(item) as source, path.open('wb') as output:
                shutil.copyfileobj(source,output)


def register():
    cache = external_files.compute_local_file_dir('stopwatch_sdk')
    specs = json.loads((ROOT / 'libraries.json').read_text('utf8'))
    def download(name):
        repo, ref, digest = specs[name]
        return fetch(cache,name+'.zip',f'https://codeload.github.com/{repo}/zip/{ref}',digest)
    with ThreadPoolExecutor(4) as pool:
        archives = dict(zip(specs,pool.map(download,specs)))
    key = hashlib.sha256((ROOT/'libraries.json').read_bytes()+Path(__file__).read_bytes()).hexdigest()[:16]
    sdk = cache / key
    if not (sdk/'.complete').exists():
        sdk.mkdir(exist_ok=True)
        for name, file in archives.items():
            dest = sdk / name
            if name.endswith('_SensorAPI'):
                dest = sdk/'BMI270_BMM150_Sensor/src'/name
            unpack(file,dest)
        # Some SDK headers define PACKED before Mooncake includes fmt. Rename
        # only the two private template parameters; keep the SDK macro intact.
        fmt_base = sdk / 'mooncake_log/src/fmt/base.h'
        fmt_text, count = re.subn(r'\bPACKED\b', 'WatchFmtPacked', fmt_base.read_text('utf8'))
        if count != 4:
            raise ValueError('Unexpected Mooncake fmt header: check make_arg overloads')
        fmt_base.write_text(fmt_text, encoding='utf8')
        # The factory HAL creates the single shared I2C bus before display init.
        for name in ('M5IOE1','M5PM1'):
            header = sdk/name/'src'/f'{name}_i2c_compat.h'
            text = header.read_text('utf8')
            text,count = re.subn(r'#if defined\(_I2C_BUS_H_\)\n#error [^#]+#endif\n#define '+name+r'_HAS_I2C_BUS 0',
                                 '#define '+name+'_HAS_I2C_BUS 1',text,count=1)
            if count != 1:
                raise ValueError(f'Unexpected {name} I2C configuration')
            header.write_text(text,'utf8')
        with (sdk/'M5IOE1/CMakeLists.txt').open('a') as file:
            file.write('\nidf_component_optional_requires(PUBLIC M5GFX)\n')
        bmi = sdk/'BMI270_BMM150_Sensor/CMakeLists.txt'
        bmi.write_text(bmi.read_text().replace('        i2c_bus','        espressif__i2c_bus'))
        (sdk/'lvgl/CMakeLists.txt').write_text('''file(GLOB_RECURSE LV_SRC "${CMAKE_CURRENT_LIST_DIR}/src/*.c")
idf_component_register(SRCS ${LV_SRC} INCLUDE_DIRS ".")
target_compile_definitions(${COMPONENT_LIB} PUBLIC LV_CONF_SKIP=1 LV_COLOR_DEPTH=16 LV_COLOR_16_SWAP=1
    LV_DISP_DEF_REFR_PERIOD=12 LV_MEM_CUSTOM=1 LV_USE_THEME_DEFAULT=0 LV_USE_THEME_BASIC=0
    LV_USE_THEME_MONO=0 LV_USE_LOG=0 LV_IMG_CACHE_DEF_SIZE=0 LV_USE_PERF_MONITOR=0)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
''')
        (sdk/'.complete').touch()

    for name in specs:
        if not name.endswith('_SensorAPI'):
            esp32.add_idf_component(name=name,path=(sdk/name).as_posix())
    for name,version in {'espressif/esp_codec_dev':'1.5.4','espressif/i2c_bus':'1.5.0',
                         'espressif/esp-dsp':'1.8.0','78/esp-wifi-connect':'3.1.3',
                         'esphome/micro-flac':'0.3.1','bblanchon/arduinojson':'7.4.2',
                         'espressif/esp_websocket_client':'1.6.1'}.items():
        esp32.add_idf_component(name=name,ref=version)
    mp3 = fetch(cache,'minimp3.h',
                'https://raw.githubusercontent.com/lieff/minimp3/afb604c06bc8beb145fecd42c0ceb5bda8795144/minimp3.h',
                '5fb296a790734772b65a5514438cc06d14f24e539c13475ff2a7f737681c82c0')
    esp32.add_extra_build_file('stopwatch/minimp3.h',mp3)
