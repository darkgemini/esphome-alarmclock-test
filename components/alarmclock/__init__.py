"""ESPHome custom component for the alarm clock."""

import os
import struct
import wave

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import automation
from esphome.components import i2c
from esphome.components.lvgl import defines as lvgl_defines
from esphome.const import CONF_ENTITY_ID, CONF_ID, CONF_NAME, CONF_ON_PRESS, CONF_TYPE
from esphome.core import CORE

DEPENDENCIES = ["i2c", "api", "lvgl"]
AUTO_LOAD = ["sensor", "switch", "button", "number", "adaptive_brightness"]

CONF_RTTTL_ID = "rtttl_id"
CONF_SPEAKER_ID = "speaker_id"
CONF_BACKLIGHT_MODE = "backlight_mode"
CONF_SPEAKER_AMP_MODE = "speaker_amp_mode"
CONF_CONTROLS_PAGE = "controls_page"
CONF_CONTROLS = "controls"
CONF_MINISPLIT_PAGE = "minisplit_page"
CONF_CLIMATE_ENTITY_ID = "climate_entity_id"
CONF_HORIZONTAL_VANE_ENTITY_ID = "horizontal_vane_entity_id"
CONF_VERTICAL_VANE_ENTITY_ID = "vertical_vane_entity_id"
CONF_FAN_MODES = "fan_modes"
CONF_HVAC_MODES = "hvac_modes"
CONF_MIN_TEMPERATURE = "min_temperature"
CONF_MAX_TEMPERATURE = "max_temperature"
CONF_TEMPERATURE_STEP = "temperature_step"
CONF_TEMPERATURE_UNIT = "temperature_unit"
CONF_SOUNDS = "sounds"
CONF_RTTTL = "rtttl"
CONF_FILE = "file"

# Must not exceed kMaxStoredSoundIndex in components/alarmclock/storage.h,
# which bounds the serialized selected_sound_index regardless of how many
# sounds are actually configured.
MAX_ALARM_SOUNDS = 16

CONTROL_TYPES = {
    "toggle": 0,
    "action": 1,
    "dimmer": 2,
}

BACKLIGHT_MODES = {
    "legacy_raw": 0,
    "stc8_register": 1,
}

SPEAKER_AMP_MODES = {
    "legacy_command": 0,
    "stc8_register": 1,
}

alarmclock_ns = cg.esphome_ns.namespace("alarmclock")
AlarmClockComponent = alarmclock_ns.class_(
    "AlarmClockComponent", cg.Component, i2c.I2CDevice
)

# Reference the RTTTL class from its namespace.
rtttl_ns = cg.esphome_ns.namespace("rtttl")
Rtttl = rtttl_ns.class_("Rtttl", cg.Component)
speaker_ns = cg.esphome_ns.namespace("speaker")
Speaker = speaker_ns.class_("Speaker", cg.Component)

CONTROL_COMMON_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_NAME): cv.string_strict,
    }
)

CONTROL_SCHEMA = cv.typed_schema(
    {
        "toggle": CONTROL_COMMON_SCHEMA.extend(
            {cv.Required(CONF_ENTITY_ID): cv.entity_id}
        ),
        "action": CONTROL_COMMON_SCHEMA.extend(
            {
                cv.Required(CONF_ON_PRESS): automation.validate_automation(single=True),
            }
        ),
        "dimmer": CONTROL_COMMON_SCHEMA.extend(
            {cv.Required(CONF_ENTITY_ID): cv.entity_id}
        ),
    },
    key=CONF_TYPE,
)

CONTROLS_PAGE_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_CONTROLS, default=[]): cv.All(
            cv.ensure_list(CONTROL_SCHEMA), cv.Length(max=6)
        ),
    }
)

def _climate_option(value):
    # YAML 1.1 parses an unquoted `off`/`on` as a boolean.
    if isinstance(value, bool):
        return "on" if value else "off"
    return cv.string_strict(value)


MINISPLIT_PAGE_SCHEMA = cv.Schema(
    {
        cv.Optional(
            CONF_CLIMATE_ENTITY_ID, default="climate.master_bedroom_climate"
        ): cv.entity_id,
        cv.Optional(
            CONF_HORIZONTAL_VANE_ENTITY_ID,
            default="select.mitsubishi_heat_pump_horizontal_vane",
        ): cv.entity_id,
        cv.Optional(
            CONF_VERTICAL_VANE_ENTITY_ID,
            default="select.mitsubishi_heat_pump_vertical_vane",
        ): cv.entity_id,
        cv.Optional(
            CONF_HVAC_MODES,
            default=["off", "heat", "cool", "heat_cool", "dry", "fan_only"],
        ): cv.All(cv.ensure_list(_climate_option), cv.Length(min=1, max=8)),
        cv.Optional(
            CONF_FAN_MODES,
            default=["auto", "quiet", "low", "medium", "high"],
        ): cv.All(cv.ensure_list(_climate_option), cv.Length(min=1, max=8)),
        cv.Optional(CONF_MIN_TEMPERATURE, default=60.0): cv.float_,
        cv.Optional(CONF_MAX_TEMPERATURE, default=88.0): cv.float_,
        cv.Optional(CONF_TEMPERATURE_STEP, default=1.0): cv.positive_float,
        cv.Optional(CONF_TEMPERATURE_UNIT, default="°F"): cv.string_strict,
    }
)


def _validate_wav_file(value):
    value = cv.string(value)
    # CORE.relative_config_path() returns a pathlib.Path on this ESPHome
    # version; normalize to str so wave.open() treats it as a filename to
    # open rather than an already-open file-like object (it only special-
    # cases str, so anything else falls through to calling .read() on it
    # directly and crashes).
    path = str(CORE.relative_config_path(value))
    if not os.path.isfile(path):
        raise cv.Invalid(f"Could not find alarm sound WAV file '{path}'")
    return path


SOUND_COMMON_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_NAME): cv.string_strict,
    }
)

SOUND_SCHEMA = cv.typed_schema(
    {
        "rtttl": SOUND_COMMON_SCHEMA.extend(
            {cv.Required(CONF_RTTTL): cv.string_strict}
        ),
        "sample": SOUND_COMMON_SCHEMA.extend(
            {cv.Required(CONF_FILE): _validate_wav_file}
        ),
    },
    key=CONF_TYPE,
)

SOUNDS_SCHEMA = cv.All(
    cv.ensure_list(SOUND_SCHEMA), cv.Length(min=1, max=MAX_ALARM_SOUNDS)
)


def _wav_to_pcm_bytes(path):
    # Resamples to 16-bit mono PCM @ 16kHz, matching the i2s_audio speaker
    # config. Mirrors scripts/wav_to_pcm.py's convert() logic; duplicated here
    # (rather than imported) because ESPHome's external_components git source
    # only checks out this component's own directory (the `path: components`
    # tree), not the repo's top-level scripts/ directory.
    with wave.open(path, "rb") as source:
        if source.getcomptype() != "NONE" or source.getsampwidth() != 2:
            raise cv.Invalid(
                f"'{path}' must be uncompressed 16-bit PCM WAV (got sample "
                f"width {source.getsampwidth()} bytes, comptype "
                f"{source.getcomptype()})"
            )
        source_rate = source.getframerate()
        channel_count = source.getnchannels()
        frame_count = source.getnframes()
        samples = struct.unpack(
            f"<{frame_count * channel_count}h", source.readframes(frame_count)
        )

    mono = [
        sum(samples[frame * channel_count : (frame + 1) * channel_count])
        // channel_count
        for frame in range(frame_count)
    ]
    output_count = round(frame_count * 16000 / source_rate)
    pcm_values = []
    for output_index in range(output_count):
        source_position = output_index * source_rate / 16000
        lower = min(int(source_position), frame_count - 1)
        upper = min(lower + 1, frame_count - 1)
        fraction = source_position - lower
        value = round(mono[lower] + (mono[upper] - mono[lower]) * fraction)
        pcm_values.append(max(-32768, min(32767, value)))
    return struct.pack(f"<{len(pcm_values)}h", *pcm_values)


def _emit_pcm_array(symbol, data):
    lines = [f"static const uint8_t {symbol}[] = {{"]
    for offset in range(0, len(data), 16):
        chunk = data[offset : offset + 16]
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    lines.append("};")
    cg.add_global(cg.RawStatement("\n".join(lines)))


def _validate_minisplit(config):
    if CONF_MINISPLIT_PAGE not in config:
        return config
    minisplit = config[CONF_MINISPLIT_PAGE]
    if minisplit[CONF_MIN_TEMPERATURE] >= minisplit[CONF_MAX_TEMPERATURE]:
        raise cv.Invalid("min_temperature must be less than max_temperature")
    return config


CONFIG_SCHEMA = (
    cv.All(
        cv.Schema(
            {
                cv.GenerateID(): cv.declare_id(AlarmClockComponent),
                cv.Optional(CONF_RTTTL_ID): cv.use_id(Rtttl),
                cv.Optional(CONF_SPEAKER_ID): cv.use_id(Speaker),
                cv.Optional(CONF_BACKLIGHT_MODE, default="legacy_raw"): cv.enum(
                    BACKLIGHT_MODES, lower=True
                ),
                cv.Optional(
                    CONF_SPEAKER_AMP_MODE, default="legacy_command"
                ): cv.enum(SPEAKER_AMP_MODES, lower=True),
                cv.Optional(CONF_CONTROLS_PAGE): CONTROLS_PAGE_SCHEMA,
                cv.Optional(CONF_MINISPLIT_PAGE): MINISPLIT_PAGE_SCHEMA,
                cv.Optional(CONF_SOUNDS, default=[]): SOUNDS_SCHEMA,
            }
        )
        .extend(cv.COMPONENT_SCHEMA)
        .extend(i2c.i2c_device_schema(0x30)),
        _validate_minisplit,
    )
)


def _enable_lvgl_color_filter(config):
    # Night dimming shades the UI with an LVGL color filter, which LVGL
    # compiles out unless LV_USE_COLOR_FILTER is set; ESPHome never sets it.
    # Done at validation time so it lands before lvgl writes lv_conf.h.
    lvgl_defines.add_define("LV_USE_COLOR_FILTER", "1")
    return config


FINAL_VALIDATE_SCHEMA = _enable_lvgl_color_filter


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await i2c.register_i2c_device(var, config)

    if CONF_RTTTL_ID in config:
        rtttl = await cg.get_variable(config[CONF_RTTTL_ID])
        cg.add(var.set_rtttl(rtttl))
    if CONF_SPEAKER_ID in config:
        speaker = await cg.get_variable(config[CONF_SPEAKER_ID])
        cg.add(var.set_speaker(speaker))

    cg.add(var.set_backlight_mode(config[CONF_BACKLIGHT_MODE]))
    cg.add(var.set_speaker_amp_mode(config[CONF_SPEAKER_AMP_MODE]))

    for index, sound in enumerate(config[CONF_SOUNDS]):
        if sound[CONF_TYPE] == "rtttl":
            cg.add(var.add_rtttl_sound(sound[CONF_NAME], sound[CONF_RTTTL]))
        else:
            pcm = _wav_to_pcm_bytes(sound[CONF_FILE])
            symbol = f"{config[CONF_ID]}_sound_{index}_pcm"
            _emit_pcm_array(symbol, pcm)
            cg.add(
                var.add_sample_sound(
                    sound[CONF_NAME], cg.RawExpression(symbol), len(pcm)
                )
            )

    if controls_page := config.get(CONF_CONTROLS_PAGE):
        cg.add(var.enable_controls_page())
        for index, control in enumerate(controls_page[CONF_CONTROLS]):
            entity_id = control.get(CONF_ENTITY_ID, "")
            cg.add(
                var.add_control(
                    CONTROL_TYPES[control[CONF_TYPE]],
                    control[CONF_NAME],
                    entity_id,
                )
            )
            if control[CONF_TYPE] == "action":
                await automation.build_automation(
                    var.get_control_action_trigger(index),
                    [],
                    control[CONF_ON_PRESS],
                )

    if minisplit := config.get(CONF_MINISPLIT_PAGE):
        cg.add(var.enable_minisplit_page())
        cg.add(var.set_climate_entity_id(minisplit[CONF_CLIMATE_ENTITY_ID]))
        cg.add(
            var.set_horizontal_vane_entity_id(
                minisplit[CONF_HORIZONTAL_VANE_ENTITY_ID]
            )
        )
        cg.add(
            var.set_vertical_vane_entity_id(
                minisplit[CONF_VERTICAL_VANE_ENTITY_ID]
            )
        )
        cg.add(
            var.set_temperature_limits(
                minisplit[CONF_MIN_TEMPERATURE],
                minisplit[CONF_MAX_TEMPERATURE],
                minisplit[CONF_TEMPERATURE_STEP],
            )
        )
        cg.add(var.set_temperature_unit(minisplit[CONF_TEMPERATURE_UNIT]))
        for mode in minisplit[CONF_HVAC_MODES]:
            cg.add(var.add_hvac_mode(mode))
        for mode in minisplit[CONF_FAN_MODES]:
            cg.add(var.add_fan_mode(mode))
