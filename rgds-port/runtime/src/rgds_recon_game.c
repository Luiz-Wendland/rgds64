#include "rgds_recon_game.h"
#include "rgds_memory.h"

#include <stdbool.h>
#include <string.h>

#if defined(__LP64__) || defined(_LP64)
_Static_assert(sizeof(rgds_vec3s_t) == 6u, "rgds_vec3s_t size");
_Static_assert(sizeof(rgds_collision_header_t) == 72u, "CollisionHeader LP64 size");
_Static_assert(_Alignof(rgds_collision_header_t) == 8u, "CollisionHeader LP64 align");
_Static_assert(sizeof(rgds_skeleton_header_t) == 16u, "SkeletonHeader LP64 size");
_Static_assert(_Alignof(rgds_skeleton_header_t) == 8u, "SkeletonHeader LP64 align");
_Static_assert(sizeof(rgds_flex_skeleton_header_t) == 24u, "FlexSkeletonHeader LP64 size");
_Static_assert(offsetof(rgds_flex_skeleton_header_t, dlist_count) == 16u, "FlexSkeletonHeader dListCount offset");
_Static_assert(_Alignof(rgds_flex_skeleton_header_t) == 8u, "FlexSkeletonHeader LP64 align");
_Static_assert(sizeof(rgds_standard_limb_t) == 16u, "StandardLimb LP64 size");
_Static_assert(_Alignof(rgds_standard_limb_t) == 8u, "StandardLimb LP64 align");
_Static_assert(sizeof(rgds_animation_header_t) == 32u, "AnimationHeader LP64 size");
_Static_assert(_Alignof(rgds_animation_header_t) == 8u, "AnimationHeader LP64 align");
_Static_assert(sizeof(rgds_link_animation_header_t) == 16u, "LinkAnimationHeader LP64 size");
_Static_assert(_Alignof(rgds_link_animation_header_t) == 8u, "LinkAnimationHeader LP64 align");
_Static_assert(sizeof(rgds_scene_cmd_t) == 8u, "SceneCmd LP64 size");
_Static_assert(_Alignof(rgds_scene_cmd_t) == 8u, "SceneCmd LP64 align");
_Static_assert(sizeof(rgds_path_t) == 16u, "Path LP64 size");
_Static_assert(_Alignof(rgds_path_t) == 8u, "Path LP64 align");
_Static_assert(offsetof(rgds_path_t, additional_path_index) == 1u, "MM Path additionalPathIndex");
_Static_assert(offsetof(rgds_path_t, custom_value) == 2u, "MM Path customValue");
_Static_assert(offsetof(rgds_path_t, points) == 8u, "Path points");
_Static_assert(sizeof(rgds_message_table_entry_t) == 16u, "MessageTableEntry LP64 size");
_Static_assert(_Alignof(rgds_message_table_entry_t) == 8u, "MessageTableEntry LP64 align");
_Static_assert(sizeof(rgds_audio_table_header_t) == 16u, "AudioTableHeader LP64 size");
_Static_assert(sizeof(rgds_audio_table_entry_t) == 16u, "AudioTableEntry LP64 size");
_Static_assert(sizeof(rgds_soundfont_t) == 32u, "SoundFont LP64 size");
_Static_assert(_Alignof(rgds_soundfont_t) == 16u, "SoundFont LP64 align");
#endif

static uint16_t read_be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static int16_t read_be_s16(const uint8_t* p) {
    return (int16_t)read_be16(p);
}

static uint32_t read_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static bool is_ptr_aligned(const void* ptr, size_t align) {
    if (align <= 1u) {
        return true;
    }
    return ((uintptr_t)ptr & (align - 1u)) == 0u;
}

static rgds_status_t resolve_seg_ptr(
    uint32_t seg_addr,
    size_t min_bytes,
    size_t required_align,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx,
    void** out_ptr) {
    if (out_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    *out_ptr = NULL;
    if (seg_addr == 0u) {
        return RGDS_OK;
    }
    if (resolve_fn == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    void* resolved = NULL;
    rgds_status_t st = resolve_fn(user_ctx, seg_addr, min_bytes, required_align, &resolved);
    if (st != RGDS_OK) {
        return st;
    }
    if (resolved == NULL || !is_ptr_aligned(resolved, required_align)) {
        return RGDS_ERR_BAD_STATE;
    }
    *out_ptr = resolved;
    return RGDS_OK;
}

rgds_status_t rgds_recon_collision_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_collision_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (wire == NULL || out == NULL || wire_bytes < RGDS_COLLISION_HEADER_WIRE_BYTES) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!is_ptr_aligned(out, _Alignof(rgds_collision_header_t))) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_collision_header_t tmp;
    memset(&tmp, 0, sizeof(tmp));

    tmp.min_bounds.x = read_be_s16(wire + 0u);
    tmp.min_bounds.y = read_be_s16(wire + 2u);
    tmp.min_bounds.z = read_be_s16(wire + 4u);
    tmp.max_bounds.x = read_be_s16(wire + 6u);
    tmp.max_bounds.y = read_be_s16(wire + 8u);
    tmp.max_bounds.z = read_be_s16(wire + 10u);
    tmp.num_vertices = read_be16(wire + 12u);
    uint32_t vtx_seg = read_be32(wire + 16u);
    tmp.num_polygons = read_be16(wire + 20u);
    uint32_t poly_seg = read_be32(wire + 24u);
    uint32_t surf_seg = read_be32(wire + 28u);
    uint32_t bg_cam_seg = read_be32(wire + 32u);
    tmp.num_water_boxes = read_be16(wire + 36u);
    uint32_t water_seg = read_be32(wire + 40u);
    if ((tmp.num_vertices && !vtx_seg) || (tmp.num_polygons && !poly_seg) ||
        (tmp.num_water_boxes && !water_seg)) {
        memset(out, 0, sizeof(*out));
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_status_t st = resolve_seg_ptr(
        vtx_seg, (size_t)tmp.num_vertices * sizeof(rgds_vec3s_t), 2u, resolve_fn, user_ctx, &tmp.vtx_list);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    st = resolve_seg_ptr(
        poly_seg, (size_t)tmp.num_polygons * 16u, 4u, resolve_fn, user_ctx, &tmp.poly_list);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    st = resolve_seg_ptr(
        surf_seg, 8u, 4u, resolve_fn, user_ctx, &tmp.surface_type_list);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    st = resolve_seg_ptr(
        bg_cam_seg, 16u, 8u, resolve_fn, user_ctx, &tmp.bg_cam_list);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    st = resolve_seg_ptr(
        water_seg, (size_t)tmp.num_water_boxes * 16u, 4u, resolve_fn, user_ctx, &tmp.water_boxes);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }

    *out = tmp;
    return RGDS_OK;
}

rgds_status_t rgds_recon_skeleton_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_skeleton_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (wire == NULL || out == NULL || wire_bytes < RGDS_SKELETON_HEADER_WIRE_BYTES) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!is_ptr_aligned(out, _Alignof(rgds_skeleton_header_t))) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_skeleton_header_t tmp;
    memset(&tmp, 0, sizeof(tmp));

    uint32_t seg_ptr = read_be32(wire + 0u);
    tmp.limb_count = wire[4];
    if (tmp.limb_count && !seg_ptr) {
        memset(out, 0, sizeof(*out));
        return RGDS_ERR_INVALID_ARG;
    }

    void* resolved = NULL;
    rgds_status_t st = resolve_seg_ptr(
        seg_ptr, (size_t)tmp.limb_count * sizeof(void*), sizeof(void*), resolve_fn, user_ctx, &resolved);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    tmp.segment = (void**)resolved;
    *out = tmp;
    return RGDS_OK;
}

rgds_status_t rgds_recon_flex_skeleton_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_flex_skeleton_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (!wire || !out || wire_bytes < RGDS_FLEX_SKELETON_HEADER_WIRE_BYTES ||
        !is_ptr_aligned(out, _Alignof(rgds_flex_skeleton_header_t))) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_flex_skeleton_header_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    rgds_status_t st = rgds_recon_skeleton_header(
        wire, RGDS_SKELETON_HEADER_WIRE_BYTES, &tmp.sh, resolve_fn, user_ctx);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    tmp.dlist_count = wire[8];
    memcpy(out, &tmp, sizeof(tmp));
    return RGDS_OK;
}

rgds_status_t rgds_recon_standard_limb(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_standard_limb_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (wire == NULL || out == NULL || wire_bytes < RGDS_STANDARD_LIMB_WIRE_BYTES) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!is_ptr_aligned(out, _Alignof(rgds_standard_limb_t))) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_standard_limb_t tmp;
    memset(&tmp, 0, sizeof(tmp));

    tmp.joint_pos.x = read_be_s16(wire + 0u);
    tmp.joint_pos.y = read_be_s16(wire + 2u);
    tmp.joint_pos.z = read_be_s16(wire + 4u);
    tmp.child = wire[6];
    tmp.sibling = wire[7];
    uint32_t dl_seg = read_be32(wire + 8u);

    rgds_status_t st = resolve_seg_ptr(dl_seg, 8u, 8u, resolve_fn, user_ctx, &tmp.dlist);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }

    *out = tmp;
    return RGDS_OK;
}

rgds_status_t rgds_recon_limb_table(
    const uint8_t* wire,
    size_t wire_bytes,
    void** out_ptrs,
    size_t max_limbs,
    size_t* out_limb_count,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (wire == NULL || wire_bytes == 0u || (wire_bytes % 4u) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t count = wire_bytes / 4u;
    if (out_limb_count != NULL) {
        *out_limb_count = count;
    }
    if (out_ptrs == NULL) {
        return RGDS_OK;
    }
    if (!is_ptr_aligned(out_ptrs, sizeof(void*)) || count > max_limbs) {
        return (count > max_limbs) ? RGDS_ERR_RESOURCE_LIMIT : RGDS_ERR_INVALID_ARG;
    }

    for (size_t i = 0u; i < count; i++) {
        uint32_t seg = read_be32(wire + i * 4u);
        void* resolved = NULL;
        rgds_status_t st = resolve_seg_ptr(
            seg, sizeof(rgds_standard_limb_t), _Alignof(rgds_standard_limb_t), resolve_fn, user_ctx, &resolved);
        if (st != RGDS_OK) {
            memset(out_ptrs, 0, count * sizeof(void*));
            return st;
        }
        out_ptrs[i] = resolved;
    }
    return RGDS_OK;
}

rgds_status_t rgds_recon_animation_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_animation_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (wire == NULL || out == NULL || wire_bytes < RGDS_ANIMATION_HEADER_WIRE_BYTES) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!is_ptr_aligned(out, _Alignof(rgds_animation_header_t))) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_animation_header_t tmp;
    memset(&tmp, 0, sizeof(tmp));

    tmp.frame_count = read_be_s16(wire + 0u);
    uint32_t frame_data_seg = read_be32(wire + 4u);
    uint32_t joint_idx_seg = read_be32(wire + 8u);
    tmp.static_index_max = read_be16(wire + 12u);

    void* fd_ptr = NULL;
    rgds_status_t st = resolve_seg_ptr(frame_data_seg, 2u, 2u, resolve_fn, user_ctx, &fd_ptr);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    tmp.frame_data = (int16_t*)fd_ptr;

    st = resolve_seg_ptr(joint_idx_seg, 6u, 2u, resolve_fn, user_ctx, &tmp.joint_indices);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }

    *out = tmp;
    return RGDS_OK;
}

rgds_status_t rgds_recon_link_animation_header(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_link_animation_header_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (wire == NULL || out == NULL || wire_bytes < RGDS_LINK_ANIMATION_HEADER_WIRE_BYTES) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!is_ptr_aligned(out, _Alignof(rgds_link_animation_header_t))) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_link_animation_header_t tmp;
    memset(&tmp, 0, sizeof(tmp));

    tmp.frame_count = read_be_s16(wire + 0u);
    uint32_t seg_ptr = read_be32(wire + 4u);

    size_t min_bytes = (tmp.frame_count > 0) ? ((size_t)tmp.frame_count * RGDS_PLAYER_ANIM_FRAME_BYTES) : 0u;
    rgds_status_t st = resolve_seg_ptr(seg_ptr, min_bytes, 2u, resolve_fn, user_ctx, &tmp.segment);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }

    *out = tmp;
    return RGDS_OK;
}

rgds_status_t rgds_recon_player_animation_data(
    const uint8_t* wire,
    size_t wire_bytes,
    int16_t* out_frames,
    size_t max_s16_elems,
    size_t* out_s16_count) {
    if (wire == NULL || wire_bytes == 0u || (wire_bytes % RGDS_PLAYER_ANIM_FRAME_BYTES) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t s16_count = wire_bytes / 2u;
    if (out_s16_count != NULL) {
        *out_s16_count = s16_count;
    }
    if (out_frames == NULL) {
        return RGDS_OK;
    }
    if (!is_ptr_aligned(out_frames, 2u) || s16_count > max_s16_elems) {
        return (s16_count > max_s16_elems) ? RGDS_ERR_RESOURCE_LIMIT : RGDS_ERR_INVALID_ARG;
    }
    for (size_t i = 0u; i < s16_count; i++) {
        out_frames[i] = read_be_s16(wire + i * 2u);
    }
    return RGDS_OK;
}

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
    size_t* out_reloc_count) {
    if (wire == NULL || wire_bytes < RGDS_SCENE_CMD_WIRE_BYTES || (wire_bytes % RGDS_SCENE_CMD_WIRE_BYTES) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }

    size_t max_possible = wire_bytes / RGDS_SCENE_CMD_WIRE_BYTES;
    size_t cmd_count = 0u;
    bool found_end = false;
    for (size_t i = 0u; i < max_possible; i++) {
        uint32_t w0 = read_be32(wire + i * RGDS_SCENE_CMD_WIRE_BYTES);
        cmd_count++;
        if (((w0 >> 24) & 0xFFu) == RGDS_SCENE_CMD_END_OPCODE) {
            found_end = true;
            break;
        }
    }
    if (!found_end) {
        return RGDS_ERR_INVALID_ARG;
    }

    if (out_cmd_count != NULL) {
        *out_cmd_count = cmd_count;
    }
    if (out_cmds == NULL) {
        return RGDS_OK;
    }
    if (!is_ptr_aligned(out_cmds, _Alignof(rgds_scene_cmd_t))) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (cmd_count > max_cmds) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    size_t reloc_count = 0u;
    for (size_t i = 0u; i < cmd_count; i++) {
        uint32_t w0 = read_be32(wire + i * RGDS_SCENE_CMD_WIRE_BYTES);
        uint32_t w1 = read_be32(wire + i * RGDS_SCENE_CMD_WIRE_BYTES + 4u);
        uint32_t seg_id = (w1 >> 24) & 0xFFu;

        if (seg_id >= 0x01u && seg_id <= 0x0Fu) {
            void* resolved = NULL;
            rgds_status_t st = resolve_seg_ptr(w1, 1u, 8u, resolve_fn, user_ctx, &resolved);
            if (st != RGDS_OK) {
                memset(out_cmds, 0, cmd_count * sizeof(rgds_scene_cmd_t));
                return st;
            }
            if (out_relocs != NULL) {
                if (reloc_count >= max_relocs) {
                    memset(out_cmds, 0, cmd_count * sizeof(rgds_scene_cmd_t));
                    return RGDS_ERR_RESOURCE_LIMIT;
                }
                out_relocs[reloc_count].cmd_index = i;
                out_relocs[reloc_count].seg_addr = w1;
                out_relocs[reloc_count].resolved_ptr = resolved;
            }
            reloc_count++;

            uint32_t low_w1 = 0u;
            if (rgds_addr_to_gbi_word(resolved, &low_w1) == RGDS_OK) {
                w1 = low_w1;
            } else if (out_relocs == NULL) {
                memset(out_cmds, 0, cmd_count * sizeof(rgds_scene_cmd_t));
                return RGDS_ERR_INVALID_ARG;
            }
        }

        out_cmds[i].w0 = w0;
        out_cmds[i].w1 = w1;
    }

    if (out_reloc_count != NULL) {
        *out_reloc_count = reloc_count;
    }
    return RGDS_OK;
}

rgds_status_t rgds_recon_path_list(
    rgds_game_family_t family,
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_path_t* out_paths,
    size_t max_paths,
    size_t* out_path_count,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if ((family != RGDS_GAME_FAMILY_OOT && family != RGDS_GAME_FAMILY_MM) ||
        !wire || !wire_bytes || wire_bytes % RGDS_PATH_WIRE_BYTES) {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t count = wire_bytes / RGDS_PATH_WIRE_BYTES;
    if (count > SIZE_MAX / sizeof(rgds_path_t)) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }
    /* Validate count/pointer consistency even when measuring storage. */
    for (size_t i = 0u; i < count; ++i) {
        const uint8_t* row = wire + i * RGDS_PATH_WIRE_BYTES;
        if (row[0] && !read_be32(row + 4u)) {
            return RGDS_ERR_INVALID_ARG;
        }
    }
    if (out_paths != NULL) {
        if (count > max_paths) return RGDS_ERR_RESOURCE_LIMIT;
        if (!is_ptr_aligned(out_paths, _Alignof(rgds_path_t))) return RGDS_ERR_INVALID_ARG;
        memset(out_paths, 0, count * sizeof(*out_paths));
        for (size_t i = 0u; i < count; ++i) {
            const uint8_t* row = wire + i * RGDS_PATH_WIRE_BYTES;
            void* resolved = NULL;
            rgds_status_t st = resolve_seg_ptr(read_be32(row + 4u),
                (size_t)row[0] * sizeof(rgds_vec3s_t), 2u, resolve_fn, user_ctx, &resolved);
            if (st != RGDS_OK) {
                memset(out_paths, 0, count * sizeof(*out_paths));
                return st;
            }
            out_paths[i].count = row[0];
            if (family == RGDS_GAME_FAMILY_MM) {
                out_paths[i].additional_path_index = row[1];
                out_paths[i].custom_value = read_be_s16(row + 2u);
            }
            out_paths[i].points = resolved;
        }
    }
    if (out_path_count != NULL) *out_path_count = count;
    return RGDS_OK;
}

rgds_status_t rgds_recon_cutscene(
    const uint8_t* wire,
    size_t wire_bytes,
    uint32_t* out_words,
    size_t max_words,
    size_t* out_word_count) {
    if (wire == NULL || wire_bytes == 0u || (wire_bytes % 4u) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t words = wire_bytes / 4u;
    if (out_word_count != NULL) {
        *out_word_count = words;
    }
    if (out_words == NULL) {
        return RGDS_OK;
    }
    if (!is_ptr_aligned(out_words, 4u) || words > max_words) {
        return (words > max_words) ? RGDS_ERR_RESOURCE_LIMIT : RGDS_ERR_INVALID_ARG;
    }
    for (size_t i = 0u; i < words; i++) {
        out_words[i] = read_be32(wire + i * 4u);
    }
    return RGDS_OK;
}

rgds_status_t rgds_recon_message_table(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_message_table_entry_t* out_entries,
    size_t max_entries,
    size_t* out_entry_count,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (wire == NULL || wire_bytes == 0u || (wire_bytes % RGDS_MSG_TABLE_ENTRY_WIRE_BYTES) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t count = wire_bytes / RGDS_MSG_TABLE_ENTRY_WIRE_BYTES;
    if (out_entry_count != NULL) {
        *out_entry_count = count;
    }
    if (out_entries == NULL) {
        return RGDS_OK;
    }
    if (!is_ptr_aligned(out_entries, _Alignof(rgds_message_table_entry_t)) || count > max_entries) {
        return (count > max_entries) ? RGDS_ERR_RESOURCE_LIMIT : RGDS_ERR_INVALID_ARG;
    }

    for (size_t i = 0u; i < count; i++) {
        const uint8_t* row = wire + i * RGDS_MSG_TABLE_ENTRY_WIRE_BYTES;
        uint16_t text_id = read_be16(row + 0u);
        uint8_t type_pos = row[2];
        uint32_t seg_ptr = read_be32(row + 4u);

        void* resolved = NULL;
        rgds_status_t st = resolve_seg_ptr(seg_ptr, 1u, 1u, resolve_fn, user_ctx, &resolved);
        if (st != RGDS_OK) {
            memset(out_entries, 0, count * sizeof(rgds_message_table_entry_t));
            return st;
        }
        out_entries[i].text_id = text_id;
        out_entries[i].type_pos = type_pos;
        out_entries[i].segment = (const char*)resolved;
    }
    return RGDS_OK;
}

static const rgds_message_opcode_arg_t s_oot_msg_opcodes[] = {
    {0x05u, 1u}, /* COLOR */
    {0x06u, 1u}, /* SHIFT */
    {0x07u, 2u}, /* TEXTID */
    {0x0Cu, 1u}, /* BOX_BREAK_DELAYED */
    {0x0Eu, 1u}, /* FADE */
    {0x11u, 2u}, /* FADE2 */
    {0x12u, 2u}, /* SFX */
    {0x13u, 1u}, /* ITEM_ICON */
    {0x14u, 1u}, /* TEXT_SPEED */
    {0x15u, 3u}, /* BACKGROUND */
    {0x1Eu, 1u}, /* HIGHSCORE */
};

/* MM NES control bytes from the pinned donor message_data_fmt_nes.h.
 * Colors and TEXT_SPEED are single bytes; the regular message header is
 * 11 bytes and MESSAGE_END is 0xBF. Staff messages use another profile. */
static const rgds_message_opcode_arg_t s_mm_msg_opcodes[] = {
    {0x14u, 1u}, /* SHIFT */
    {0x1Bu, 2u}, /* BOX_BREAK_DELAYED */
    {0x1Cu, 2u}, /* FADE */
    {0x1Du, 2u}, /* FADE_SKIPPABLE */
    {0x1Eu, 2u}, /* SFX */
    {0x1Fu, 2u}, /* DELAY */
};

rgds_status_t rgds_message_profile_default(
    rgds_game_family_t family,
    rgds_message_profile_t* out_profile) {
    if (out_profile == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (family == RGDS_GAME_FAMILY_OOT) {
        out_profile->family = RGDS_GAME_FAMILY_OOT;
        out_profile->end_marker = RGDS_MSG_END_DEFAULT;
        out_profile->header_bytes = 0u;
        out_profile->opcodes = s_oot_msg_opcodes;
        out_profile->opcode_count = sizeof(s_oot_msg_opcodes) / sizeof(s_oot_msg_opcodes[0]);
        return RGDS_OK;
    }
    if (family == RGDS_GAME_FAMILY_MM) {
        out_profile->family = RGDS_GAME_FAMILY_MM;
        out_profile->end_marker = RGDS_MM_NES_MSG_END;
        out_profile->header_bytes = RGDS_MM_NES_MSG_HEADER_BYTES;
        out_profile->opcodes = s_mm_msg_opcodes;
        out_profile->opcode_count = sizeof(s_mm_msg_opcodes) / sizeof(s_mm_msg_opcodes[0]);
        return RGDS_OK;
    }
    return RGDS_ERR_INVALID_ARG;
}

static size_t lookup_opcode_args(const rgds_message_profile_t* profile, uint8_t opcode) {
    if (profile == NULL || profile->opcodes == NULL) {
        return 0u;
    }
    for (size_t i = 0u; i < profile->opcode_count; i++) {
        if (profile->opcodes[i].opcode == opcode) {
            return profile->opcodes[i].arg_bytes;
        }
    }
    return 0u;
}

rgds_status_t rgds_recon_message_payload(
    const uint8_t* wire,
    size_t wire_bytes,
    const rgds_message_profile_t* profile,
    uint8_t* out_bytes,
    size_t max_bytes,
    size_t* out_len) {
    if (wire == NULL || wire_bytes == 0u || profile == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (profile->family != RGDS_GAME_FAMILY_OOT && profile->family != RGDS_GAME_FAMILY_MM) {
        return RGDS_ERR_INVALID_ARG;
    }

    if (profile->header_bytes >= wire_bytes || profile->opcode_count > 256u ||
        (profile->opcode_count && !profile->opcodes)) {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t pos = profile->header_bytes;
    bool found_end = false;
    while (pos < wire_bytes) {
        uint8_t b = wire[pos++];
        if (b == profile->end_marker) {
            found_end = true;
            break;
        }
        size_t extra = lookup_opcode_args(profile, b);
        if (extra > wire_bytes - pos) {
            return RGDS_ERR_INVALID_ARG;
        }
        pos += extra;
    }
    if (!found_end) {
        return RGDS_ERR_INVALID_ARG;
    }

    if (out_bytes != NULL) {
        if (pos > max_bytes) return RGDS_ERR_RESOURCE_LIMIT;
        memmove(out_bytes, wire, pos);
    }
    if (out_len != NULL) *out_len = pos;
    return RGDS_OK;
}

rgds_status_t rgds_recon_audio_table(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_audio_table_header_t* out_header,
    rgds_audio_table_entry_t* out_entries,
    size_t max_entries,
    size_t* out_entry_count) {
    if (wire == NULL || out_header == NULL || wire_bytes < 16u || (wire_bytes % 16u) != 0u) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!is_ptr_aligned(out_header, _Alignof(rgds_audio_table_header_t))) {
        return RGDS_ERR_INVALID_ARG;
    }

    int16_t num_entries = read_be_s16(wire + 0u);
    if (num_entries < 0) {
        return RGDS_ERR_INVALID_ARG;
    }
    size_t available_entries = (wire_bytes - 16u) / RGDS_AUDIO_TABLE_ENTRY_WIRE_BYTES;
    if ((size_t)num_entries > available_entries) {
        return RGDS_ERR_INVALID_ARG;
    }

    if (out_entry_count != NULL) {
        *out_entry_count = (size_t)num_entries;
    }
    if (out_entries != NULL && (size_t)num_entries > max_entries) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }

    out_header->num_entries = num_entries;
    out_header->unk_medium_param = read_be_s16(wire + 2u);
    out_header->rom_addr = read_be32(wire + 4u);
    memcpy(out_header->pad, wire + 8u, sizeof(out_header->pad));

    if (out_entries != NULL) {
        for (size_t i = 0u; i < (size_t)num_entries; i++) {
            const uint8_t* e = wire + 16u + i * RGDS_AUDIO_TABLE_ENTRY_WIRE_BYTES;
            out_entries[i].rom_addr = read_be32(e + 0u);
            out_entries[i].size = read_be32(e + 4u);
            out_entries[i].medium = (int8_t)e[8];
            out_entries[i].cache_policy = (int8_t)e[9];
            out_entries[i].short_data1 = read_be_s16(e + 10u);
            out_entries[i].short_data2 = read_be_s16(e + 12u);
            out_entries[i].short_data3 = read_be_s16(e + 14u);
        }
    }
    return RGDS_OK;
}

static rgds_status_t copy_aligned_audio_blob(
    const uint8_t* wire,
    size_t wire_bytes,
    void* out_buf,
    size_t out_buf_size,
    size_t* out_bytes) {
    if (wire == NULL || wire_bytes == 0u || out_buf == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!is_ptr_aligned(out_buf, RGDS_AUDIO_PREP_ALIGN)) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (wire_bytes > out_buf_size) {
        return RGDS_ERR_RESOURCE_LIMIT;
    }
    memcpy(out_buf, wire, wire_bytes);
    if (out_bytes != NULL) {
        *out_bytes = wire_bytes;
    }
    return RGDS_OK;
}

rgds_status_t rgds_recon_sample_bank(
    const uint8_t* wire,
    size_t wire_bytes,
    void* out_buf,
    size_t out_buf_size,
    size_t* out_bytes) {
    return copy_aligned_audio_blob(wire, wire_bytes, out_buf, out_buf_size, out_bytes);
}

rgds_status_t rgds_recon_soundfont(
    const uint8_t* wire,
    size_t wire_bytes,
    rgds_soundfont_t* out,
    rgds_recon_ptr_resolve_fn resolve_fn,
    void* user_ctx) {
    if (wire == NULL || out == NULL || wire_bytes < RGDS_SOUNDFONT_WIRE_BYTES) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (!is_ptr_aligned(out, RGDS_AUDIO_PREP_ALIGN)) {
        return RGDS_ERR_INVALID_ARG;
    }

    rgds_soundfont_t tmp;
    memset(&tmp, 0, sizeof(tmp));

    tmp.num_instruments = wire[0];
    tmp.num_drums = wire[1];
    tmp.sample_bank_id1 = wire[2];
    tmp.sample_bank_id2 = wire[3];
    tmp.num_sfx = read_be16(wire + 4u);

    uint32_t inst_seg = read_be32(wire + 8u);
    uint32_t drum_seg = read_be32(wire + 12u);
    uint32_t sfx_seg = read_be32(wire + 16u);

    void* inst_ptr = NULL;
    rgds_status_t st = resolve_seg_ptr(
        inst_seg, (size_t)tmp.num_instruments * sizeof(void*), RGDS_AUDIO_PREP_ALIGN, resolve_fn, user_ctx, &inst_ptr);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    tmp.instruments = (void**)inst_ptr;

    void* drum_ptr = NULL;
    st = resolve_seg_ptr(
        drum_seg, (size_t)tmp.num_drums * sizeof(void*), RGDS_AUDIO_PREP_ALIGN, resolve_fn, user_ctx, &drum_ptr);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }
    tmp.drums = (void**)drum_ptr;

    st = resolve_seg_ptr(
        sfx_seg, (size_t)tmp.num_sfx * 8u, RGDS_AUDIO_PREP_ALIGN, resolve_fn, user_ctx, &tmp.sound_effects);
    if (st != RGDS_OK) {
        memset(out, 0, sizeof(*out));
        return st;
    }

    *out = tmp;
    return RGDS_OK;
}

rgds_status_t rgds_recon_sequence(
    const uint8_t* wire,
    size_t wire_bytes,
    void* out_buf,
    size_t out_buf_size,
    size_t* out_bytes) {
    return copy_aligned_audio_blob(wire, wire_bytes, out_buf, out_buf_size, out_bytes);
}
