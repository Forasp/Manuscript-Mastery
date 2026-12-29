// Environment & lights: the presentation parameters the engine's renderers read.
//
// Environment is the scene's sky in data form: a colour, and optionally a panorama (an
// equirectangular image asset, drawn around the camera at infinity) with a tint — attach it to any scene object
// (conventionally an "Environment" object at the top level). Light turns an object into a
// directional light: its world-space forward is the light direction; the fields are the
// dial-able parts. None of this is sim state: the renderer reads it and the state hash does
// not include it.
//
// TWO LIGHTING MODELS (the design ruling, 2026-11-25; docs/decisions.md ▸ Lighting models).
// project.json "lighting_model": "simple" (the default) draws one sun with Lambert + rim,
// exactly as every Bliss game always has; "advanced" adds PointLight / SpotLight, shadows,
// a hemisphere ambient, fog and material maps. Every field below that only the advanced
// model reads is APPENDED to its table, so a scene written before it reads back the
// default and the simple model never looks at it.
#include "game_registry.h"

using bliss::ComponentTypeDef;
using bliss::FieldDef;

namespace game {

static const FieldDef ENV_FIELDS[] = {
    { "sky_r", 20, 0, 1000, 10 },
    { "sky_g", 27, 0, 1000, 10 },
    { "sky_b", 50, 0, 1000, 10 },
    { "sky_texture", 0, 0, 0, 0, bliss::FIELD_STRING },   // an equirectangular image asset; none = the colour
    { "sky_tint_r", 1000, 0, 2000, 10 },
    { "sky_tint_g", 1000, 0, 2000, 10 },
    { "sky_tint_b", 1000, 0, 2000, 10 },
    // ---- advanced lighting model only (appended 2026-11-25)
    { "ambient_r", 420, 0, 2000, 10 },
    { "ambient_g", 440, 0, 2000, 10 },
    { "ambient_b", 520, 0, 2000, 10 },
    { "ground_r", 260, 0, 2000, 10 },
    { "ground_g", 230, 0, 2000, 10 },
    { "ground_b", 200, 0, 2000, 10 },
    { "ambient", 350, 0, 4000, 10 },
    { "fog_r", 120, 0, 2000, 10 },
    { "fog_g", 110, 0, 2000, 10 },
    { "fog_b", 100, 0, 2000, 10 },
    { "fog_density", 0, 0, 1000, 1 },       // milli per metre
    { "fog_start", 0, 0, 1000000, 100 },    // milli metres
    { "exposure", 1000, 50, 8000, 10 },
    { "shafts", 0, 0, 4000, 10 },           // appended 2026-11-25 (atmosphere)
};
static const FieldDef LIGHT_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "intensity", 1000, 0, 3000, 100 },
    { "col_r", 1000, 0, 1000, 10 },
    { "col_g", 950, 0, 1000, 10 },
    { "col_b", 880, 0, 1000, 10 },
    // ---- advanced lighting model only (appended 2026-11-25)
    { "shadows", 1000, 0, 1000, 1000 },
    { "shadow_distance", 30000, 1000, 500000, 1000 },
};
// PointLight is the first ten; SpotLight all thirteen (a spot is a point with a cone, and its
// cone may show in the air: `beam`, appended 2026-11-26, docs/lighting.md ▸ Beams).
static const FieldDef LOCAL_LIGHT_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "intensity", 1000, 0, 50000, 100 },
    { "col_r", 1000, 0, 1000, 10 },
    { "col_g", 820, 0, 1000, 10 },
    { "col_b", 600, 0, 1000, 10 },
    { "range", 6000, 100, 200000, 100 },
    { "flicker", 0, 0, 1000, 10 },
    { "flicker_speed", 6000, 0, 30000, 100 },
    { "shadows", 0, 0, 1000, 1000 },
    { "bounce", 150, 0, 1000, 10 },
    { "inner_angle", 15000, 0, 89000, 500 },
    { "outer_angle", 30000, 1000, 89000, 500 },
    { "beam", 0, 0, 8000, 50 },
};

// ---- atmosphere, particles, decals (2026-11-25) --------------------------------------------
static const FieldDef ATMO_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "time", 12000, 0, 24000, 250 },              // hours (×1000): the scrubber
    { "season", 0, 0, 4000, 250 },                 // 0 winter · 1 spring · 2 summer · 3 autumn, wrapping
    { "sun", -1, 0, 0, 0, bliss::FIELD_ENTITY },
    { "drive_sun_dir", 1000, 0, 1000, 1000 },
};
static const FieldDef ATMO_KEY_FIELDS[] = {
    { "time", 12000, 0, 24000, 250 },
    { "season", -1000, -1000, 3000, 1000 },        // -1 = every season
    { "sun_r", 1000, 0, 1000, 10 }, { "sun_g", 950, 0, 1000, 10 }, { "sun_b", 880, 0, 1000, 10 },
    { "sun_intensity", 1000, 0, 5000, 50 },
    { "sun_elevation", 45000, -90000, 90000, 1000 },
    { "sun_azimuth", 0, -360000, 360000, 1000 },
    { "sky_r", 20, 0, 1000, 10 }, { "sky_g", 27, 0, 1000, 10 }, { "sky_b", 50, 0, 1000, 10 },
    { "ambient_r", 420, 0, 2000, 10 }, { "ambient_g", 440, 0, 2000, 10 }, { "ambient_b", 520, 0, 2000, 10 },
    { "ground_r", 260, 0, 2000, 10 }, { "ground_g", 230, 0, 2000, 10 }, { "ground_b", 200, 0, 2000, 10 },
    { "ambient", 350, 0, 4000, 10 },
    { "fog_r", 120, 0, 2000, 10 }, { "fog_g", 110, 0, 2000, 10 }, { "fog_b", 100, 0, 2000, 10 },
    { "fog_density", 0, 0, 1000, 1 },
    { "exposure", 1000, 50, 8000, 10 },
    { "shafts", 0, 0, 4000, 10 },
};
static const FieldDef EMITTER_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "rate", 20000, 0, 2000000, 1000 },
    { "lifetime", 3000, 50, 60000, 100 },
    { "speed", 300, 0, 50000, 50 },
    { "spread", 25000, 0, 180000, 1000 },
    { "gravity", 0, -50000, 50000, 100 },
    { "drag", 0, 0, 20000, 100 },
    { "turbulence", 0, 0, 20000, 50 },
    { "size", 60, 1, 20000, 5 },
    { "size_end", 60, 0, 20000, 5 },
    { "col_r", 1000, 0, 1000, 10 }, { "col_g", 1000, 0, 1000, 10 }, { "col_b", 1000, 0, 1000, 10 },
    { "col_end_r", 1000, 0, 1000, 10 }, { "col_end_g", 1000, 0, 1000, 10 }, { "col_end_b", 1000, 0, 1000, 10 },
    { "alpha", 1000, 0, 1000, 10 }, { "alpha_end", 0, 0, 1000, 10 },
    { "shape", 0, 0, 2000, 1000 },
    { "extent", 0, 0, 100000, 50 },
    { "blend", 0, 0, 1000, 1000 },
    { "lit", 1000, 0, 1000, 1000 },
    { "max", 256000, 1000, 16384000, 1000 },   // slots, milli like every field (1000 = 1)
    { "emissive", 0, 0, 20000, 50 },
};
static const FieldDef DECAL_FIELDS[] = {
    { "on", 1000, 0, 1000, 1000 },
    { "material", 0, 0, 0, 0, bliss::FIELD_STRING },
    { "size_x", 1000, 10, 100000, 50 }, { "size_y", 500, 10, 100000, 50 }, { "size_z", 1000, 10, 100000, 50 },
    { "opacity", 1000, 0, 1000, 10 },
    { "mode", 0, 0, 1000, 1000 },
    { "variant", 0, 0, 4095000, 1000 },
    { "angle_fade", 500, 0, 1000, 10 },
    { "col_r", 1000, 0, 1000, 10 }, { "col_g", 1000, 0, 1000, 10 }, { "col_b", 1000, 0, 1000, 10 },
};
// authored → runtime, as tint and visibility do: a scene opens at its authored time, an
// inspector edit moves the picture at once, and a game's world_atmosphere_set writes rt_*.
static void atmo_sync(bliss::i32, void* st) {
    auto* a = static_cast<AtmosphereState*>(st);
    a->rt_time = a->time; a->rt_season = a->season;
}
static void atmo_changed(bliss::i32 e, void* st, bliss::u32) { atmo_sync(e, st); }

void game_env_register(bliss::ComponentSystem& cs) {
    ComponentTypeDef d{};
    d.name = "Environment";
    d.fields = ENV_FIELDS; d.field_count = sizeof(ENV_FIELDS) / sizeof(ENV_FIELDS[0]);
    d.state_size = sizeof(EnvironmentState);
    d.capacity = 4;
    TYPES.environment = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "Light";
    d.fields = LIGHT_FIELDS; d.field_count = sizeof(LIGHT_FIELDS) / sizeof(LIGHT_FIELDS[0]);
    d.state_size = sizeof(LightState);
    d.capacity = 16;
    TYPES.light = cs.register_type(d);

    // Registered AFTER Environment and Light: registration order is part of the serialized
    // contract, and appending types leaves every existing type id where it was.
    ComponentTypeDef pl{};
    pl.name = "PointLight";
    pl.fields = LOCAL_LIGHT_FIELDS; pl.field_count = 10;
    pl.state_size = sizeof(LocalLightState);
    pl.capacity = 256;
    TYPES.point_light = cs.register_type(pl);

    ComponentTypeDef sl{};
    sl.name = "SpotLight";
    sl.fields = LOCAL_LIGHT_FIELDS; sl.field_count = 13;
    sl.state_size = sizeof(LocalLightState);
    sl.capacity = 128;
    TYPES.spot_light = cs.register_type(sl);

    // ---- 2026-11-25: atmosphere, particles, decals (docs/atmosphere.md). Appended again.
    ComponentTypeDef at{};
    at.name = "Atmosphere";
    at.fields = ATMO_FIELDS; at.field_count = sizeof(ATMO_FIELDS) / sizeof(ATMO_FIELDS[0]);
    at.state_size = sizeof(AtmosphereState);
    at.capacity = 4;
    at.on_attach = &atmo_sync; at.on_field_changed = &atmo_changed;
    TYPES.atmosphere = cs.register_type(at);

    ComponentTypeDef ak{};
    ak.name = "AtmosphereKey";
    ak.fields = ATMO_KEY_FIELDS; ak.field_count = sizeof(ATMO_KEY_FIELDS) / sizeof(ATMO_KEY_FIELDS[0]);
    ak.state_size = sizeof(AtmosphereKeyState);
    ak.capacity = 64;
    TYPES.atmosphere_key = cs.register_type(ak);

    ComponentTypeDef pe{};
    pe.name = "ParticleEmitter";
    pe.fields = EMITTER_FIELDS; pe.field_count = sizeof(EMITTER_FIELDS) / sizeof(EMITTER_FIELDS[0]);
    pe.state_size = sizeof(ParticleEmitterState);
    // 2048 (2026-11-28; was 256): one ParticleEmitter per effect prop, and a scene of 32 regions with
    // its props each carrying one filled 256, so a cue's emitter could not be attached at all. Only awake
    // regions' emitters are listed and drawn (EMIT_MAX in render_atmo.inc), so the pool costs memory, not frames.
    pe.capacity = 2048;
    TYPES.particle_emitter = cs.register_type(pe);

    ComponentTypeDef dc{};
    dc.name = "Decal";
    dc.fields = DECAL_FIELDS; dc.field_count = sizeof(DECAL_FIELDS) / sizeof(DECAL_FIELDS[0]);
    dc.state_size = sizeof(DecalState);
    dc.capacity = 512;
    TYPES.decal = cs.register_type(dc);
}

} // namespace game
