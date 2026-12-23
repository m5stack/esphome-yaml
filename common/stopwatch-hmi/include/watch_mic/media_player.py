import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import media_player, media_source

WatchMusic = cg.esphome_ns.namespace('watch_mic').class_('WatchMusic', media_player.MediaPlayer)
CONFIG_SCHEMA = media_player.media_player_schema(WatchMusic).extend({
    cv.Required("stream"): cv.use_id(media_source.MediaSource),
})

async def to_code(config):
    player = await media_player.new_media_player(config)
    stream = await cg.get_variable(config["stream"])
    cg.add(player.attach(stream))
