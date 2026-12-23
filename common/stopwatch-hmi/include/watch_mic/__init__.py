"""Hardware and media integration for the M5Stack StopWatch."""
from pathlib import Path
import esphome.config_validation as cv
from esphome.components import esp32, font
from esphome.core import CORE
from . import artwork, bridge, configuration

ROOT = Path(__file__).parent
DEPENDENCIES = ['esp32','api','psram','voice_assistant']
CONFIG_SCHEMA = cv.Schema({
    **{cv.Required(k): cv.Schema(v) for k, v in configuration.OPTIONS.items()},
    cv.Required('image_url'): cv.url,
    cv.Required('sound_url'): cv.url,
    cv.Required('ui_font'): font.font_file_schema,
    cv.Required('fallback_font'): font.font_file_schema,
    cv.Optional('chinese_glyphs',default=True): cv.boolean,
})


async def to_code(config):
    from . import libraries
    out = Path(CORE.relative_build_path('stopwatch'))
    if not esp32.add_extra_build_file('partitions.csv',ROOT.parents[1]/'board/partitions.csv'):
        raise ValueError('StopWatch requires its factory partition layout')
    esp32.request_wifi(ap=True)
    esp32.request_tls()
    for name in ('driver','esp_driver_i2c','esp_driver_i2s','esp_driver_ledc','esp_http_client',
                 'esp_http_server','esp_lcd','wear_levelling','fatfs','sdmmc','esp_adc','esp_driver_sdmmc','json','esp_phy','tcp_transport'):
        esp32.include_builtin_idf_component(name)
    libraries.register()
    bridge.prepare(out/'bridge', ROOT/'firmware')
    artwork.generate(config,out)
    configuration.generate(config, out)
    esp32.add_src_cmake((ROOT/'watch.cmake').read_text('utf8').replace('@FIRMWARE@',(ROOT/'firmware').as_posix()))
