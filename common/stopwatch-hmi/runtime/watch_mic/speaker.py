import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import audio, speaker
from esphome.const import CONF_ID

WatchSpeaker = cg.esphome_ns.namespace('watch_mic').class_('WatchSpeaker', speaker.Speaker)
CONFIG_SCHEMA = cv.All(
    speaker.SPEAKER_SCHEMA.extend({cv.GenerateID(): cv.declare_id(WatchSpeaker)}),
    lambda config: audio.set_stream_limits(16, 16, 1, 1, 16000, 16000)(config) or config,
)

async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await speaker.register_speaker(var, config)
