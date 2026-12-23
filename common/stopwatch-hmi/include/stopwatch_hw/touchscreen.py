"""Single sampler for the LVGL and factory applications."""
from pathlib import Path
from esphome import pins
import esphome.codegen as cg
from esphome.components import touchscreen
import esphome.config_validation as cv
from esphome.core import CORE
from . import constants

Touch = cg.esphome_ns.namespace('stopwatch_hw').class_('Touch', touchscreen.Touchscreen)
CONFIG_SCHEMA = touchscreen.TOUCHSCREEN_SCHEMA.extend({
    cv.GenerateID(): cv.declare_id(Touch),
    cv.Required('interrupt_pin'): pins.internal_gpio_input_pin_number,
    cv.Required('max_age'): cv.positive_time_period_milliseconds,
})

async def to_code(config):
    var = cg.new_Pvariable(config['id'])
    await touchscreen.register_touchscreen(var,config)
    interval = config['update_interval'].total_milliseconds
    age = config['max_age'].total_milliseconds
    if not 1 <= interval <= age:
        raise cv.Invalid('Touch update_interval must be between 1ms and max_age')
    constants(Path(CORE.relative_build_path('stopwatch')), 'watch_touch', {
        'touch_interrupt_pin':config['interrupt_pin'], 'touch_sample_interval':interval, 'touch_max_age':age})
