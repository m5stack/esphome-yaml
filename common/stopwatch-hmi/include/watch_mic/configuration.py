"""Validate factory HAL settings and emit the header consumed by the native UI."""
import json
import esphome.config_validation as cv

LABELS = ('assist', 'music', 'settings', 'light', 'climate', 'camera', 'fan', 'alarm', 'stopwatch')
SCREEN_OFF = ('15s', '30s', '1min', 'Always on')
SAVER = ('30s', '1min', '30min', '60min')
FONT_NAMES = ('ArcClockFont', 'LauncherTitleFont', 'StopwatchButtonFont', 'StopwatchElapsedFont', 'UiCommissioner108', 'UiMontserrat16', 'UiMontserrat24', 'UiMontserrat28', 'UiMontserrat36', 'g20', 'g24', 'g36', 'g43', 'g59')


def pins(**mapping):
    # These pads are wired on the PCB, not generic expansion GPIOs.
    return {cv.Required(k): cv.one_of(f'GPIO{v}') for k, v in mapping.items()}


def font_spec(name):
    spec = {cv.Required('size'): cv.int_range(min=1, max=120), cv.Required('glyphs'): cv.string_strict}
    if not name.startswith('g'):
        spec.update({cv.Required(k): cv.int_range(min=1, max=128) for k in ('height', 'ascender')})
    return cv.Schema(spec)


def milliseconds(value):
    return cv.int_range(min=1, max=60000)(cv.positive_time_period_milliseconds(value).total_milliseconds)


OPTIONS = {
    'outputs': {**pins(amplifier_pin=14), cv.Required('primary_address'): cv.one_of(0x4F),
                cv.Required('secondary_address'): cv.one_of(0x6F)},
    'logging': {cv.Required('level'): cv.one_of('INFO', 'ERROR')},
    'buttons': pins(button_a=2, button_b=1),
    'i2c': {**pins(sda=47, scl=48), cv.Required('frequency'): cv.All(cv.frequency, cv.int_range(min=10000, max=400000))},
    'i2s': pins(mclk=18, bclk=17, data_in=16, lrclk=15, data_out=21),
    'display': {**pins(clk=40, data0=41, data1=42, data2=46, data3=45, cs=39, te=38),
                cv.Required('frequency'): cv.All(cv.frequency, cv.int_range(min=1000000, max=80000000))},
    'touch': {**pins(interrupt_pin=13), cv.Required('sample_interval'): milliseconds, cv.Required('max_age'): milliseconds},
    'camera': {cv.Required('frame_interval'): milliseconds, cv.Required('stale_timeout'): milliseconds},
    'settings': {cv.Required('screen_off'): cv.one_of(*SCREEN_OFF), cv.Required('screensaver'): cv.one_of(*SAVER)},
    'layout': {cv.Required('guide_duration'): milliseconds,
               cv.Required('labels'): {cv.Required(k): cv.All(cv.string_strict, cv.Length(min=1, max=16)) for k in LABELS}},
    'fonts': {cv.Required(k): font_spec(k) for k in FONT_NAMES},
}


def generate(config, out):
    lines = ['#pragma once', 'namespace watch_config {']
    for group in ('buttons', 'outputs', 'i2c', 'i2s', 'display', 'touch', 'camera'):
        for key, value in config[group].items():
            number = int(value.removeprefix('GPIO')) if isinstance(value, str) else int(value)
            lines.append(f'inline constexpr int {group}_{key} = {number};')
    lines.append('inline constexpr bool log_errors_only = ' + ('true;' if config['logging']['level'] == 'ERROR' else 'false;'))
    settings = config['settings']
    layout = config['layout']
    labels = ', '.join(json.dumps(layout['labels'][k], ensure_ascii=False) for k in LABELS)
    lines += [f'inline constexpr int screen_off = {SCREEN_OFF.index(settings["screen_off"])};',
              f'inline constexpr int screensaver = {SAVER.index(settings["screensaver"])};',
              f'inline constexpr int guide_duration = {layout["guide_duration"]};',
              f'inline constexpr const char* labels[] = {{{labels}}};', '}']
    (out / 'watch_config.h').write_text('\n'.join(lines) + '\n', encoding='utf8')
