#ifndef RGDS_RECON_GAME_H
#define RGDS_RECON_GAME_H

#include <stddef.h>
#include <stdint.h>

#include "rgds_runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * P2.3.4 (Structural Assets) & P2.3.5 (Messages & Audio Prep)
 *
 * Explicit N64 big-endian 32-bit wire -> ARM64 LP64 little-endian reconstruction.
 * Wire structs are never blindly memcpy'd into LP64 memory; every integer is
 * endian-swapped and every non-zero segmented pointer is validated/resolved via
 * caller-supplied callback only after target buffers are allocated/validated.
 */

#define RGDS_COLLISION_HEADER_WIRE_BYTES 44u
#define RGDS_SKELETON_HEADER_WIRE_BYTES 8u
#define RGDS_FLEX_SKELETON_HEADER_WIRE_BYTES 12u
#define RGDS_STANDARD_LIMB_WIRE_BYTES 12u
#define RGDS_ANIMATION_HEADER_WIRE_BYTES 16u
#define RGDS_LINK_ANIMATION_HEADER_WIRE_BYTES 8u
#define RGDS_PLAYER_ANIM_FRAME_BYTES 0x86u
#define RGDS_PLAYER_ANIM_FRAME_S16_COUNT (RGDS_PLAYER_ANIM_FRAME_BYTES / 2u)
#define RGDS_SCENE_CMD_WIRE_BYTES 8u
#define RGDS_SCENE_CMD_END_OPCODE 0x14u
#define RGDS_PATH_WIRE_BYTES 8u
#define RGDS_MSG_TABLE_ENTRY_WIRE_BYTES 8u
#define RGDS_MSG_END_DEFAULT 0x02u /* OoT non-wide */
#define RGDS_MM_NES_MSG_END 0xBFu
#define RGDS_MM_NES_MSG_HEADER_BYTES 11u
#define RGDS_AUDIO_TABLE_ENTRY_WIRE_BYTES 16u
#define RGDS_SOUNDFONT_WIRE_BYTES 20u
#define RGDS_AUDIO_PREP_ALIGN 16u

typedef struct rgds_vec3s_s {
    int16_t x;
    int16_t y;
    int16_t z;
} rgds_vec3s_t;

typedef struct rgds_collision_header_s {
    rgds_vec3s_t min_bounds;
    rgds_vec3s_t max_bounds;
    uint16_t num_vertices;
    void* vtx_list;
    uint16_t num_polygons;
    void* poly_list;
    void* surface_type_list;
    void* bg_cam_list;
    uint16_t num_water_boxes;
    void* water_boxes;
} rgds_collision_header_t;

typedef struct rgds_skeleton_header_s {
    void** segment;
    uint8_t limb_count;
} rgds_skeleton_header_t;

typedef struct rgds_flex_skeleton_header_s {
    /* Donor FlexSkeletonHeader embeds the entire SkeletonHeader, including
     * its tail padding. On LP64 dlist_count is at 16, not 9. */
    rgds_skeleton_header_t sh;
    uint8_t dlist_count;
} rgds_flex_skeleton_header_t;

typedef struct rgds_standard_limb_s {
    rgds_vec3s_t joint_pos;
    uint8_t child;
    uint8_t sibling;
    void* dlist;
} rgds_standard_limb_t;

typedef struct rgds_animation_header_s {
    int16_t frame_count;
    int16_t* frame_data;
    void* joint_indices;
    uint16_t static_index_max;
} rgds_animation_header_t;

typedef struct rgds_link_animation_header_s {
    int16_t frame_count;
    void* segment;
} rgds_link_animation_header_t;

typedef struct rgds_scene_cmd_s {
    _Alignas(8) uint32_t w0;
    uint32_t w1;
} rgds_scene_cmd_t;

typedef struct rgds_scene_reloc_s {
    size_t cmd_index;
    uint32_t seg_addr;
    void* resolved_ptr;
} rgds_scene_reloc_t;

typedef struct rgds_path_s {
    uint8_t count;
    /* MM fields; deterministic zero in the OoT padding bytes. */
    uint8_t additional_path_index;
    int16_t custom_value;
    rgds_vec3s_t* points;
} rgds_path_t;

typedef struct rgds_message_table_entry_s {
    uint16_t text_id;
    uint8_t type_pos;
    const char* segment;
} rgds_message_table_entry_t;

typedef enum rgds_game_family_e {
    RGDS_GAME_FAMILY_OOT = 0,
    RGDS_GAME_FAMILY_MM = 1
} rgds_game_family_t;

typedef struct rgds_message_opcode_arg_s {
    uint8_t opcode;
    uint8_t arg_bytes;
} rgds_message_opcode_arg_t;

typedef struct rgds_message_profile_s {
    rgds_game_family_t family;
    uint8_t end_marker;
    uint8_t header_bytes;
    const rgds_message_opcode_arg_t* opcodes;
    size_t opcode_count;
} rgds_message_profile_t;

typedef struct rgds_audio_table_header_s {
    _Alignas(8) int16_t num_entries;
    int16_t unk_medium_param;
    uint32_t rom_addr;
    uint8_t pad[8];
} rgds_audio_table_header_t;

typedef struct rgds_audio_table_entry_s {
    uint32_t rom_addr;
    uint32_t size;
    int8_t medium;
    int8_t cache_policy;
    int16_t short_data1;
    int16_t short_data2;
    int16_t short_data3;
} rgds_audio_table_entry_t;

typedef struct rgds_soundfont_s {
    _Alignas(16) uint8_t num_instruments;
    uint8_t num_drums;
    uint8_t sample_bank_id1;
    uint8_t sample_bank_id2;
    uint16_t num_sfx;
    void** instruments;
    void** drums;
    void* sound_effects;
} rgds_soundfont_t;

/*
 * Pointer resolution callback invoked for non-zero N64 segmented addresses.
 * Must return RGDS_OK and set *out_ptr to a non-NULL, aligned, already
 * allocated/validated target buffer.
 */
typedef rgds_status_t (*rgds_recon_ptr_resolve_fn)(
    void* user_ctx,
    uint32_t seg_addr,
    size_t min_bytes,
    size_t required_align,
    void** out_ptr);

/* P2.3.4: Structural Assets */
rgds_status_t rgds_recon_collision_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_collision_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_skeleton_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_skeleton_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_flex_skeleton_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_flex_skeleton_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_standard_limb(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_standard_limb_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_limb_table(
    const uint8_t* wire,
    size_t wire_bytes,
    void** out_ptrs,
    size_t max_limbs,
    size_t* out_limb_count,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_animation_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_animation_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_link_animation_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_link_animation_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_player_animation_data(
    const uint8_t* wire,
    size_t wire_bytes,
    int16_t* out_frames,
    size_t max_s16_elems,
    size_t* out_s16_count);

rgds_status_t rgds_recon_scene_cmds(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_scene_cmd_t* out_cmds,
    size_t max_cmds,
    size_t* out_cmd_count,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx,
    rgds_scene_reloc_t* out_relocs,
    size_t max_relocs,
    size_t* out_reloc_count);

/* The family is mandatory: MM uses bytes which are padding in OoT. */
rgds_status_t rgds_recon_path_list(
    rgds_game_family_t family,
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_path_t* out_paths,
    size_t max_paths,
    size_t* out_path_count,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_cutscene(
    const uint8_t* wire,
    size_t wire_bytes,
    uint32_t* out_words,
    size_t max_words,
    size_t* out_word_count);

/* P2.3.5: Messages & Audio Prep (data preparation only; no playback) */
rgds_status_t rgds_recon_message_table(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_message_table_entry_t* out_entries,
    size_t max_entries,
    size_t* out_entry_count,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

/* Regular non-wide US/NES messages only. Staff and JP/wide streams require
 * an explicit different profile. MM regular messages have an 11-byte header. */
rgds_status_t rgds_message_profile_default(
    rgds_game_family_t family,
    rgds_message_profile_t* out_profile);

rgds_status_t rgds_recon_message_payload(
    const uint8_t* wire,
    size_t wire_bytes,
    const rgds_message_profile_t* profile,
    uint8_t* out_bytes,
    size_t max_bytes,
    size_t* out_len);

rgds_status_t rgds_recon_audio_table(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_audio_table_header_t* out_header,
    rgds_audio_table_entry_t* out_entries,
    size_t max_entries,
    size_t* out_entry_count);

rgds_status_t rgds_recon_sample_bank(
    const uint8_t* wire,
    size_t wire_bytes,
    void* out_buf,
    size_t out_buf_size,
    size_t* out_bytes);

rgds_status_t rgds_recon_soundfont(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_soundfont_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx);

rgds_status_t rgds_recon_sequence(
    const uint8_t* wire,
    size_t wire_bytes,
    void* out_buf,
    size_t out_buf_size,
    size_t* out_bytes);

#ifdef __cplusplus
}
#endif

#endif /* RGDS_RECON_GAME_H */
