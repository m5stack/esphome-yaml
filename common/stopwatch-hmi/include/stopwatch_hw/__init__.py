"""Hardware and media integration for the M5Stack StopWatch."""
from pathlib import Path
import esphome.config_validation as cv
from esphome.components import esp32, font, i2c
from esphome import pins
import json
from esphome.core import CORE
from . import artwork, bridge

ROOT = Path(__file__).parent
DEPENDENCIES = ['esp32','i2c','lvgl','api','psram','voice_assistant','wifi','provisioning']
def fixed(n, validate):
    return cv.All(cv.ensure_list(validate), cv.Length(min=n, max=n))

CONFIG_SCHEMA = cv.Schema({
    cv.Required('i2c_id'): cv.use_id(i2c.I2CBus),
    cv.Required('expander_addresses'): fixed(2, cv.i2c_address),
    cv.Required('rtc_address'): cv.i2c_address,
    cv.Required('imu_address'): cv.i2c_address,
    cv.Required('i2s'): cv.Schema({
        cv.Required(k+'_pin'): pins.internal_gpio_output_pin_number if k != 'din' else pins.internal_gpio_input_pin_number
        for k in ('mclk','bclk','lrclk','din','dout')}),
    cv.Required('guide_duration'): cv.positive_time_period_milliseconds,
    cv.Required('camera_frame_interval'): cv.positive_time_period_milliseconds,
    cv.Required('camera_stale_timeout'): cv.positive_time_period_milliseconds,
    cv.Required('menu_labels'): fixed(9, cv.string_strict),
    cv.Required('settings_labels'): fixed(6, cv.string_strict),
    cv.Required('mode_labels'): fixed(4, cv.string_strict),
    cv.Required('mode_colors'): fixed(4, cv.hex_int_range(min=0,max=0xffffff)),
    cv.Required('progress_colors'): fixed(2, cv.hex_int_range(min=0,max=0xffffff)),
    cv.Required('status_colors'): fixed(2, cv.hex_int_range(min=0,max=0xffffff)),
    cv.Required('accent_colors'): fixed(7, cv.hex_int_range(min=0,max=0xffffff)),
    cv.Required('fonts'): artwork.FONT_SCHEMA,
    cv.Required('image_url'): cv.url,
    cv.Required('sound_url'): cv.url,
    cv.Required('ui_font'): font.font_file_schema,
    cv.Required('fallback_font'): font.font_file_schema,
    cv.Optional('chinese_glyphs',default=True): cv.boolean,
})


async def to_code(config):
    from . import libraries
    out = Path(CORE.relative_build_path('stopwatch'))
    esp32.request_tls()
    for name in ('driver','esp_driver_i2c','esp_driver_i2s','esp_driver_ledc','esp_http_client',
                 'esp_http_server','esp_lcd','wear_levelling','fatfs','sdmmc','esp_adc','esp_driver_sdmmc','json','esp_phy','tcp_transport'):
        esp32.include_builtin_idf_component(name)
    libraries.register()
    bridge.prepare(out/'bridge', ROOT.parent/'watch')
    artwork.generate(config,out)
    bus = next(item for item in CORE.config['i2c'] if item['id'] == config['i2c_id'])
    values = {'i2c_sda':bus['sda'], 'i2c_scl':bus['scl'], 'i2c_frequency':bus['frequency'],
              'outputs_primary_address':config['expander_addresses'][0],
              'outputs_secondary_address':config['expander_addresses'][1],
              'rtc_address':config['rtc_address'], 'imu_address':config['imu_address']}
    for key in ('guide_duration','camera_frame_interval','camera_stale_timeout'):
        values[key] = config[key].total_milliseconds
    for key, pin in config['i2s'].items():
        name = {'din_pin':'data_in','dout_pin':'data_out'}.get(key,key[:-4])
        values['i2s_'+name] = pin
    constants(out, 'watch_hardware', values, config)
    esp32.add_src_cmake((ROOT/'watch.cmake').read_text('utf8').replace('@WATCH@',(ROOT.parent/'watch').as_posix()))


def constants(out, name, values, config=None):
    out.mkdir(exist_ok=True,parents=True)
    lines = ['#pragma once', 'namespace watch_config {']
    for key, value in values.items():
        lines.append(f'inline constexpr int {key} = {int(value)};')
    if config:
        for key in ('menu_labels', 'settings_labels', 'mode_labels', 'mode_colors',
                    'accent_colors', 'status_colors', 'progress_colors'):
            typ = 'const char *' if key.endswith('_labels') else 'unsigned'
            items = ', '.join(json.dumps(v) for v in config[key])
            lines.append(f'inline constexpr {typ} {key}[] = {{{items}}};')
    (out / (name+'.h')).write_text('\n'.join(lines+['}', '']),encoding='utf8')
