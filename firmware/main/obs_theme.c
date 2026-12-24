#include "obs_theme.h"

static const obs_theme_t THEMES[OBS_THEME_COUNT] = {
    [OBS_THEME_AMBER] = {
        .name          = "AMBER",
        .void_ink      = OBS_HEX(0x000000),
        .panel_dark    = OBS_HEX(0x111110),
        .panel_raised  = OBS_HEX(0x1C1B19),
        .track_dark    = OBS_HEX(0x23211E),
        .spec_fill     = OBS_HEX(0x241707),
        .spec_fill_pan = OBS_HEX(0x21140C),
        .sel_glow      = OBS_HEX(0x2E1D06),
        .pink_dark     = OBS_HEX(0x2B100B),
        .red_dark      = OBS_HEX(0x300B0B),
        .paper         = OBS_HEX(0xEDEBE6),
        .accent        = OBS_HEX(0xF5A623),
        .dim_accent    = OBS_HEX(0x6E4D1B),
        .secondary     = OBS_HEX(0xF8CC66),
        .peak          = OBS_HEX(0xE8452C),
        .fault         = OBS_HEX(0xFF3B30),
        .slate         = OBS_HEX(0x8F8C84),
        .border        = OBS_HEX(0x363430),
        .ok            = OBS_HEX(0x6FD688),
        .find_ramp_min = 84,
        .ramp = {
            {   0, 0x00, 0x00, 0x00 },
            {  20, 0x0C, 0x05, 0x14 },
            {  68, 0x4A, 0x10, 0x66 },
            { 116, 0xB8, 0x26, 0x46 },
            { 164, 0xF0, 0x6E, 0x1A },
            { 214, 0xFB, 0xC2, 0x36 },
            { 255, 0xFF, 0xFC, 0xE8 },
        },
    },
    [OBS_THEME_PHOSPHOR] = {
        .name          = "PHOSPHOR",
        .void_ink      = OBS_HEX(0x000000),
        .panel_dark    = OBS_HEX(0x0E120E),
        .panel_raised  = OBS_HEX(0x171F17),
        .track_dark    = OBS_HEX(0x1D2A1F),
        .spec_fill     = OBS_HEX(0x122614),
        .spec_fill_pan = OBS_HEX(0x201E0D),
        .sel_glow      = OBS_HEX(0x26210B),
        .pink_dark     = OBS_HEX(0x2A101D),
        .red_dark      = OBS_HEX(0x2E0D0D),
        .paper         = OBS_HEX(0xF0EDE2),
        .accent        = OBS_HEX(0x9CE05A),
        .dim_accent    = OBS_HEX(0x466B30),
        .secondary     = OBS_HEX(0xF5D658),
        .peak          = OBS_HEX(0xEC5A96),
        .fault         = OBS_HEX(0xEF514C),
        .slate         = OBS_HEX(0x8C9E88),
        .border        = OBS_HEX(0x2E3D30),
        .ok            = OBS_HEX(0x9CE05A),
        .find_ramp_min = 76,
        .ramp = {
            {   0, 0x00, 0x00, 0x00 },
            {  24, 0x06, 0x16, 0x0B },
            {  76, 0x1E, 0x5A, 0x2A },
            { 132, 0x7E, 0xCF, 0x4B },
            { 184, 0xF5, 0xD6, 0x58 },
            { 226, 0xEC, 0x5A, 0x96 },
            { 255, 0xFA, 0xF6, 0xEA },
        },
    },
    [OBS_THEME_COBALT] = {
        .name          = "COBALT",
        .void_ink      = OBS_HEX(0x000000),
        .panel_dark    = OBS_HEX(0x0E1217),
        .panel_raised  = OBS_HEX(0x171E26),
        .track_dark    = OBS_HEX(0x1B2530),
        .spec_fill     = OBS_HEX(0x0B2036),
        .spec_fill_pan = OBS_HEX(0x221B0A),
        .sel_glow      = OBS_HEX(0x261E0A),
        .pink_dark     = OBS_HEX(0x2B1114),
        .red_dark      = OBS_HEX(0x300D0F),
        .paper         = OBS_HEX(0xE8EEF2),
        .accent        = OBS_HEX(0x52B2FF),
        .dim_accent    = OBS_HEX(0x2B577D),
        .secondary     = OBS_HEX(0xF2C14E),
        .peak          = OBS_HEX(0xF05454),
        .fault         = OBS_HEX(0xFF4242),
        .slate         = OBS_HEX(0x8396A6),
        .border        = OBS_HEX(0x2B3A4A),
        .ok            = OBS_HEX(0x5CE0A8),
        .find_ramp_min = 72,
        .ramp = {
            {   0, 0x00, 0x00, 0x00 },
            {  22, 0x05, 0x0D, 0x24 },
            {  74, 0x12, 0x3E, 0x94 },
            { 130, 0x1A, 0xB8, 0xDB },
            { 184, 0x9E, 0xE6, 0x67 },
            { 226, 0xF5, 0xC8, 0x42 },
            { 255, 0xF8, 0xFA, 0xFC },
        },
    },
    [OBS_THEME_CRIMSON] = {
        .name          = "CRIMSON",
        .void_ink      = OBS_HEX(0x000000),
        .panel_dark    = OBS_HEX(0x140E0E),
        .panel_raised  = OBS_HEX(0x211616),
        .track_dark    = OBS_HEX(0x2A1A1A),
        .spec_fill     = OBS_HEX(0x2B0F0D),
        .spec_fill_pan = OBS_HEX(0x29160A),
        .sel_glow      = OBS_HEX(0x33160A),
        .pink_dark     = OBS_HEX(0x360E10),
        .red_dark      = OBS_HEX(0x360A0A),
        .paper         = OBS_HEX(0xF0DFD8),
        .accent        = OBS_HEX(0xEB4D3D),
        .dim_accent    = OBS_HEX(0x702620),
        .secondary     = OBS_HEX(0xF59D42),
        .peak          = OBS_HEX(0xFFCC66),
        .fault         = OBS_HEX(0xFF3333),
        .slate         = OBS_HEX(0x9E7E78),
        .border        = OBS_HEX(0x422826),
        .ok            = OBS_HEX(0xE88D5A),
        .find_ramp_min = 76,
        .ramp = {
            {   0, 0x00, 0x00, 0x00 },
            {  22, 0x1C, 0x04, 0x06 },
            {  76, 0x6E, 0x0E, 0x16 },
            { 134, 0xD4, 0x26, 0x1E },
            { 186, 0xF2, 0x72, 0x24 },
            { 226, 0xFA, 0xBC, 0x52 },
            { 255, 0xFF, 0xF2, 0xE6 },
        },
    },
    [OBS_THEME_MONO] = {
        .name          = "MONO",
        .void_ink      = OBS_HEX(0x000000),
        .panel_dark    = OBS_HEX(0x121212),
        .panel_raised  = OBS_HEX(0x1E1E1E),
        .track_dark    = OBS_HEX(0x242424),
        .spec_fill     = OBS_HEX(0x1F1F1F),
        .spec_fill_pan = OBS_HEX(0x1A1A1A),
        .sel_glow      = OBS_HEX(0x282828),
        .pink_dark     = OBS_HEX(0x2E100E),
        .red_dark      = OBS_HEX(0x300D0D),
        .paper         = OBS_HEX(0xF2F2F2),
        .accent        = OBS_HEX(0xD8D8D8),
        .dim_accent    = OBS_HEX(0x5E5E5E),
        .secondary     = OBS_HEX(0xFFFFFF),
        .peak          = OBS_HEX(0xE84033),
        .fault         = OBS_HEX(0xFF3B30),
        .slate         = OBS_HEX(0x8C8C8C),
        .border        = OBS_HEX(0x383838),
        .ok            = OBS_HEX(0xD8D8D8),
        .find_ramp_min = 64,
        .ramp = {
            {   0, 0x00, 0x00, 0x00 },
            {  20, 0x10, 0x10, 0x10 },
            {  72, 0x42, 0x42, 0x42 },
            { 130, 0x82, 0x82, 0x82 },
            { 186, 0xC4, 0xC4, 0xC4 },
            { 228, 0xEC, 0xEC, 0xEC },
            { 255, 0xFF, 0xFF, 0xFF },
        },
    },
};

static uint8_t s_theme;

void obs_theme_set(uint8_t id)
{
    s_theme = (id < OBS_THEME_COUNT) ? id : OBS_THEME_AMBER;
}

uint8_t obs_theme_id(void)
{
    return s_theme;
}

const obs_theme_t *obs_theme(void)
{
    return &THEMES[s_theme];
}

const char *obs_theme_name(uint8_t id)
{
    return THEMES[id < OBS_THEME_COUNT ? id : 0].name;
}
