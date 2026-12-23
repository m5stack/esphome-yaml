import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import audio, microphone
from esphome.const import CONF_ID
WatchMic = cg.esphome_ns.namespace('watch_mic').class_('WatchMic', microphone.Microphone)
CONFIG_SCHEMA = cv.All(microphone.MICROPHONE_SCHEMA.extend({cv.GenerateID(): cv.declare_id(WatchMic)}), lambda config: audio.set_stream_limits(16,16,1,1,16000,16000)(config) or config)
async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await microphone.register_microphone(var,config)
