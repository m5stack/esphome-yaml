"""ESPHome display platform for the shared CO5300 panel."""
from pathlib import Path
from esphome import pins
import esphome.codegen as cg
from esphome.components import display
import esphome.config_validation as cv
from esphome.core import CORE
from . import constants, fixed

Panel = cg.esphome_ns.namespace('stopwatch_hw').class_('Panel', display.Display)
CONFIG_SCHEMA = display.FULL_DISPLAY_SCHEMA.extend({
    cv.GenerateID(): cv.declare_id(Panel),
    cv.Required('model'): cv.one_of('CO5300'),
    cv.Required('clk_pin'): pins.internal_gpio_output_pin_number,
    cv.Required('data_pins'): fixed(4, pins.internal_gpio_output_pin_number),
    cv.Required('cs_pin'): pins.internal_gpio_output_pin_number,
    cv.Required('te_pin'): pins.internal_gpio_input_pin_number,
    cv.Required('data_rate'): cv.All(cv.frequency,cv.Range(min=1000000,max=80000000)),
    cv.Required('width'): cv.int_range(min=468,max=468),
    cv.Required('height'): cv.int_range(min=466,max=466),
    cv.Required('offset_x'): cv.int_range(min=0,max=12),
})

async def to_code(config):
    var = cg.new_Pvariable(config['id'])
    await display.register_display(var,config)
    values = {'display_'+k: config[k+'_pin'] for k in ('clk','cs','te')}
    values.update({'display_data'+str(i):pin for i,pin in enumerate(config['data_pins'])})
    values.update({'display_'+k: config[k] for k in ('width','height','offset_x')})
    values['display_frequency'] = config['data_rate']
    constants(Path(CORE.relative_build_path('stopwatch')), 'watch_panel', values)
