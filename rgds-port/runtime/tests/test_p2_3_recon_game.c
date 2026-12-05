#include "rgds_recon_game.h"
#include "rgds_memory.h"
#include "rgds_runtime.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_be16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void write_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

typedef struct mock_target_s {
    uint32_t seg_addr;
    void* ptr;
    size_t size;
} mock_target_t;

typedef struct mock_resolver_ctx_s {
    mock_target_t targets[16];
    size_t count;
    uint32_t fail_seg_addr;
    int return_null;
} mock_resolver_ctx_t;

static rgds_status_t mock_resolve_ptr(
    void* user_ctx,
    uint32_t seg_addr,
    size_t min_bytes,
    size_t required_align,
    void** out_ptr) {
    mock_resolver_ctx_t* r = (mock_resolver_ctx_t*)user_ctx;
    if (r == NULL || out_ptr == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    if (r->fail_seg_addr != 0u && seg_addr == r->fail_seg_addr) {
        return RGDS_ERR_BAD_STATE;
    }
    if (r->return_null) {
        *out_ptr = NULL;
        return RGDS_OK;
    }
    for (size_t i = 0u; i < r->count; i++) {
        if (r->targets[i].seg_addr == seg_addr) {
            if (r->targets[i].size < min_bytes) {
                return RGDS_ERR_INVALID_ARG;
            }
            if (required_align > 1u && (((uintptr_t)r->targets[i].ptr & (required_align - 1u)) != 0u)) {
                return RGDS_ERR_BAD_STATE;
            }
            *out_ptr = r->targets[i].ptr;
            return RGDS_OK;
        }
    }
    return RGDS_ERR_INVALID_ARG;
}

/* Field layouts transcribed from the pinned donor declarations, not from
 * N64-size comments: MM z64animation.h (99c1f702), z64path.h (b2de0118),
 * OoT animation.h (fdf14843), path.h (56918762).
 * Compile the native shapes to detect LP64 padding/offset drift. */
typedef struct donor_skeleton_s {
    void** segment;
    uint8_t limbCount;
} donor_skeleton_t;
typedef struct donor_flex_s {
    donor_skeleton_t sh;
    uint8_t dListCount;
} donor_flex_t;
typedef struct donor_mm_path_s {
    uint8_t count;
    uint8_t additionalPathIndex;
    int16_t customValue;
    rgds_vec3s_t* points;
} donor_mm_path_t;
typedef struct donor_oot_path_s {
    uint8_t count;
    rgds_vec3s_t* points;
} donor_oot_path_t;

static void test_lp64_sizes_and_alignments(void) {
    assert(sizeof(rgds_vec3s_t) == 6u);
    assert(sizeof(rgds_collision_header_t) == 72u);
    assert(_Alignof(rgds_collision_header_t) == 8u);
    assert(sizeof(rgds_skeleton_header_t) == 16u);
    assert(_Alignof(rgds_skeleton_header_t) == 8u);
    assert(sizeof(rgds_flex_skeleton_header_t) == 24u);
    assert(sizeof(rgds_flex_skeleton_header_t) == sizeof(donor_flex_t));
    assert(offsetof(rgds_flex_skeleton_header_t, dlist_count) == offsetof(donor_flex_t, dListCount));
    assert(_Alignof(rgds_flex_skeleton_header_t) == 8u);
    assert(sizeof(rgds_standard_limb_t) == 16u);
    assert(_Alignof(rgds_standard_limb_t) == 8u);
    assert(sizeof(rgds_animation_header_t) == 32u);
    assert(_Alignof(rgds_animation_header_t) == 8u);
    assert(sizeof(rgds_link_animation_header_t) == 16u);
    assert(_Alignof(rgds_link_animation_header_t) == 8u);
    assert(sizeof(rgds_scene_cmd_t) == 8u);
    assert(_Alignof(rgds_scene_cmd_t) == 8u);
    assert(sizeof(rgds_path_t) == 16u);
    assert(sizeof(rgds_path_t) == sizeof(donor_mm_path_t));
    assert(sizeof(rgds_path_t) == sizeof(donor_oot_path_t));
    assert(offsetof(rgds_path_t, additional_path_index) == offsetof(donor_mm_path_t, additionalPathIndex));
    assert(offsetof(rgds_path_t, custom_value) == offsetof(donor_mm_path_t, customValue));
    assert(offsetof(rgds_path_t, points) == offsetof(donor_mm_path_t, points));
    assert(offsetof(rgds_path_t, points) == offsetof(donor_oot_path_t, points));
    assert(_Alignof(rgds_path_t) == 8u);
    assert(sizeof(rgds_message_table_entry_t) == 16u);
    assert(_Alignof(rgds_message_table_entry_t) == 8u);
    assert(sizeof(rgds_audio_table_header_t) == 16u);
    assert(sizeof(rgds_audio_table_entry_t) == 16u);
    assert(sizeof(rgds_soundfont_t) == 32u);
    assert(_Alignof(rgds_soundfont_t) == 16u);
}

static void test_collision_header(rgds_arena_t* arena) {
    void* vtx_buf = rgds_arena_alloc(arena, 24u, 8u);
    void* poly_buf = rgds_arena_alloc(arena, 32u, 8u);
    void* surf_buf = rgds_arena_alloc(arena, 16u, 8u);
    void* cam_buf = rgds_arena_alloc(arena, 16u, 8u);
    void* water_buf = rgds_arena_alloc(arena, 16u, 8u);
    assert(vtx_buf && poly_buf && surf_buf && cam_buf && water_buf);

    mock_resolver_ctx_t rctx;
    memset(&rctx, 0, sizeof(rctx));
    rctx.targets[0] = (mock_target_t){0x06001000u, vtx_buf, 24u};
    rctx.targets[1] = (mock_target_t){0x06001040u, poly_buf, 32u};
    rctx.targets[2] = (mock_target_t){0x06001080u, surf_buf, 16u};
    rctx.targets[3] = (mock_target_t){0x060010C0u, cam_buf, 16u};
    rctx.targets[4] = (mock_target_t){0x06001100u, water_buf, 16u};
    rctx.count = 5u;

    uint8_t wire[44];
    memset(wire, 0, sizeof(wire));
    write_be16(wire + 0u, (uint16_t)(int16_t)-100);
    write_be16(wire + 2u, (uint16_t)(int16_t)-200);
    write_be16(wire + 4u, (uint16_t)(int16_t)-300);
    write_be16(wire + 6u, 100u);
    write_be16(wire + 8u, 200u);
    write_be16(wire + 10u, 300u);
    write_be16(wire + 12u, 4u);
    write_be32(wire + 16u, 0x06001000u);
    write_be16(wire + 20u, 2u);
    write_be32(wire + 24u, 0x06001040u);
    write_be32(wire + 28u, 0x06001080u);
    write_be32(wire + 32u, 0x060010C0u);
    write_be16(wire + 36u, 1u);
    write_be32(wire + 40u, 0x06001100u);

    rgds_collision_header_t out;
    assert(rgds_recon_collision_header(wire, sizeof(wire), &out, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(out.min_bounds.x == -100 && out.min_bounds.y == -200 && out.min_bounds.z == -300);
    assert(out.max_bounds.x == 100 && out.max_bounds.y == 200 && out.max_bounds.z == 300);
    assert(out.num_vertices == 4u && out.vtx_list == vtx_buf);
    assert(out.num_polygons == 2u && out.poly_list == poly_buf);
    assert(out.surface_type_list == surf_buf);
    assert(out.bg_cam_list == cam_buf);
    assert(out.num_water_boxes == 1u && out.water_boxes == water_buf);

    /* Negative controls: truncated, NULL resolver, unresolved target, resolver returning NULL */
    assert(rgds_recon_collision_header(wire, 43u, &out, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);
    assert(rgds_recon_collision_header(wire, sizeof(wire), &out, NULL, NULL) == RGDS_ERR_INVALID_ARG);
    assert(out.vtx_list == NULL && out.water_boxes == NULL);

    rctx.fail_seg_addr = 0x06001100u;
    assert(rgds_recon_collision_header(wire, sizeof(wire), &out, mock_resolve_ptr, &rctx) == RGDS_ERR_BAD_STATE);
    assert(out.vtx_list == NULL && out.water_boxes == NULL);
    rctx.fail_seg_addr = 0u;

    rctx.targets[3].size = 8u; /* N64 BgCamInfo, too small for LP64 */
    assert(rgds_recon_collision_header(wire, sizeof(wire), &out, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);
    rctx.targets[3].size = 16u;
    write_be32(wire + 16u, 0u); /* positive vertex count without vertices */
    assert(rgds_recon_collision_header(wire, sizeof(wire), &out, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);
    write_be32(wire + 16u, 0x06001000u);
    rctx.return_null = 1;
    assert(rgds_recon_collision_header(wire, sizeof(wire), &out, mock_resolve_ptr, &rctx) == RGDS_ERR_BAD_STATE);
}

static void test_skeleton_and_limbs(rgds_arena_t* arena) {
    void* limb_table_buf = rgds_arena_alloc(arena, 16u, 8u);
    void* limb0_buf = rgds_arena_alloc(arena, 16u, 8u);
    void* dl_buf = rgds_arena_alloc(arena, 16u, 8u);
    assert(limb_table_buf && limb0_buf && dl_buf);

    mock_resolver_ctx_t rctx;
    memset(&rctx, 0, sizeof(rctx));
    rctx.targets[0] = (mock_target_t){0x06000110u, limb_table_buf, 16u};
    rctx.targets[1] = (mock_target_t){0x06000100u, limb0_buf, 16u};
    rctx.targets[2] = (mock_target_t){0x06000050u, dl_buf, 16u};
    rctx.count = 3u;

    /* SkeletonHeader */
    uint8_t skel_wire[8] = {0};
    write_be32(skel_wire + 0u, 0x06000110u);
    skel_wire[4] = 2u;
    rgds_skeleton_header_t skel;
    assert(rgds_recon_skeleton_header(skel_wire, sizeof(skel_wire), &skel, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(skel.segment == (void**)limb_table_buf && skel.limb_count == 2u);
    assert(rgds_recon_skeleton_header(skel_wire, 7u, &skel, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);

    /* FlexSkeletonHeader (12B: SkeletonHeader 8B + u8 dListCount at offset 8) */
    uint8_t flex_wire[12] = {0};
    write_be32(flex_wire + 0u, 0x06000110u);
    flex_wire[4] = 2u;
    flex_wire[5] = 0xEEu; /* N64 padding is NOT dListCount */
    flex_wire[8] = 5u;
    rgds_flex_skeleton_header_t flex;
    assert(rgds_recon_flex_skeleton_header(flex_wire, sizeof(flex_wire), &flex, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(flex.sh.segment == (void**)limb_table_buf && flex.sh.limb_count == 2u && flex.dlist_count == 5u);
    donor_flex_t ref_flex;
    memset(&ref_flex, 0, sizeof(ref_flex));
    ref_flex.sh.segment = limb_table_buf;
    ref_flex.sh.limbCount = 2u;
    ref_flex.dListCount = 5u;
    assert(!memcmp(&flex, &ref_flex, sizeof(flex)));
    assert(rgds_recon_flex_skeleton_header(flex_wire, 11u, &flex, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);
    write_be32(flex_wire, 0u);
    assert(rgds_recon_flex_skeleton_header(flex_wire, sizeof(flex_wire), &flex, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);

    /* StandardLimb */
    uint8_t limb_wire[12] = {0};
    write_be16(limb_wire + 0u, 10u);
    write_be16(limb_wire + 2u, (uint16_t)(int16_t)-20);
    write_be16(limb_wire + 4u, 30u);
    limb_wire[6] = 1u;
    limb_wire[7] = 0xFFu;
    write_be32(limb_wire + 8u, 0x06000050u);
    rgds_standard_limb_t limb;
    assert(rgds_recon_standard_limb(limb_wire, sizeof(limb_wire), &limb, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(limb.joint_pos.x == 10 && limb.joint_pos.y == -20 && limb.joint_pos.z == 30);
    assert(limb.child == 1u && limb.sibling == 0xFFu && limb.dlist == dl_buf);
    assert(rgds_recon_standard_limb(limb_wire, 11u, &limb, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);

    /* LimbTable: 2 entries (one valid, one NULL) */
    uint8_t lt_wire[8] = {0};
    write_be32(lt_wire + 0u, 0x06000100u);
    write_be32(lt_wire + 4u, 0u);
    void* out_ptrs[2] = {NULL, NULL};
    size_t limb_cnt = 0u;
    assert(rgds_recon_limb_table(lt_wire, sizeof(lt_wire), out_ptrs, 2u, &limb_cnt, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(limb_cnt == 2u && out_ptrs[0] == limb0_buf && out_ptrs[1] == NULL);
    assert(rgds_recon_limb_table(lt_wire, sizeof(lt_wire), out_ptrs, 1u, &limb_cnt, mock_resolve_ptr, &rctx) == RGDS_ERR_RESOURCE_LIMIT);
    assert(rgds_recon_limb_table(lt_wire, 6u, out_ptrs, 2u, &limb_cnt, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);
}

static void test_animations(rgds_arena_t* arena) {
    void* fd_buf = rgds_arena_alloc(arena, 64u, 8u);
    void* ji_buf = rgds_arena_alloc(arena, 32u, 8u);
    void* player_anim_buf = rgds_arena_alloc(arena, 2u * RGDS_PLAYER_ANIM_FRAME_BYTES, 8u);
    assert(fd_buf && ji_buf && player_anim_buf);

    mock_resolver_ctx_t rctx;
    memset(&rctx, 0, sizeof(rctx));
    rctx.targets[0] = (mock_target_t){0x06002000u, fd_buf, 64u};
    rctx.targets[1] = (mock_target_t){0x06002100u, ji_buf, 32u};
    rctx.targets[2] = (mock_target_t){0x04003000u, player_anim_buf, 2u * RGDS_PLAYER_ANIM_FRAME_BYTES};
    rctx.count = 3u;

    uint8_t anim_wire[16] = {0};
    write_be16(anim_wire + 0u, 24u);
    write_be32(anim_wire + 4u, 0x06002000u);
    write_be32(anim_wire + 8u, 0x06002100u);
    write_be16(anim_wire + 12u, 3u);
    rgds_animation_header_t anim;
    assert(rgds_recon_animation_header(anim_wire, sizeof(anim_wire), &anim, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(anim.frame_count == 24 && anim.frame_data == (int16_t*)fd_buf && anim.joint_indices == ji_buf && anim.static_index_max == 3u);
    assert(rgds_recon_animation_header(anim_wire, 15u, &anim, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);

    uint8_t lanim_wire[8] = {0};
    write_be16(lanim_wire + 0u, 2u);
    write_be32(lanim_wire + 4u, 0x04003000u);
    rgds_link_animation_header_t lanim;
    assert(rgds_recon_link_animation_header(lanim_wire, sizeof(lanim_wire), &lanim, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(lanim.frame_count == 2 && lanim.segment == player_anim_buf);
    assert(rgds_recon_link_animation_header(lanim_wire, 7u, &lanim, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);

    /* PlayerAnimationData (0x86 stride s16 swap) */
    uint8_t pad_wire[RGDS_PLAYER_ANIM_FRAME_BYTES];
    for (size_t i = 0u; i < RGDS_PLAYER_ANIM_FRAME_S16_COUNT; i++) {
        write_be16(pad_wire + i * 2u, (uint16_t)(0x1000u + i));
    }
    int16_t pad_out[RGDS_PLAYER_ANIM_FRAME_S16_COUNT];
    size_t s16_cnt = 0u;
    assert(rgds_recon_player_animation_data(pad_wire, sizeof(pad_wire), pad_out, RGDS_PLAYER_ANIM_FRAME_S16_COUNT, &s16_cnt) == RGDS_OK);
    assert(s16_cnt == RGDS_PLAYER_ANIM_FRAME_S16_COUNT);
    assert(pad_out[0] == 0x1000 && pad_out[66] == (int16_t)(0x1000u + 66u));
    assert(rgds_recon_player_animation_data(pad_wire, 0x84u, pad_out, RGDS_PLAYER_ANIM_FRAME_S16_COUNT, &s16_cnt) == RGDS_ERR_INVALID_ARG);
    assert(rgds_recon_player_animation_data(pad_wire, sizeof(pad_wire), pad_out, 10u, &s16_cnt) == RGDS_ERR_RESOURCE_LIMIT);
}

static void test_scene_path_cutscene(rgds_arena_t* arena) {
    void* room_buf = rgds_arena_alloc(arena, 64u, 8u);
    void* pts_buf = rgds_arena_alloc(arena, 32u, 8u);
    assert(room_buf && pts_buf);

    mock_resolver_ctx_t rctx;
    memset(&rctx, 0, sizeof(rctx));
    rctx.targets[0] = (mock_target_t){0x02000040u, room_buf, 64u};
    rctx.targets[1] = (mock_target_t){0x02000050u, pts_buf, 32u};
    rctx.count = 2u;

    /* SceneCmd[] */
    uint8_t scene_wire[24];
    write_be32(scene_wire + 0u, 0x01000000u);
    write_be32(scene_wire + 4u, 0x02000040u);
    write_be32(scene_wire + 8u, 0x14000000u); /* SCENE_CMD_END */
    write_be32(scene_wire + 12u, 0x00000000u);
    write_be32(scene_wire + 16u, 0xDEADBEEFu); /* trailing bytes ignored after END */
    write_be32(scene_wire + 20u, 0xCAFEBABEu);

    rgds_scene_cmd_t cmds[4];
    rgds_scene_reloc_t relocs[4];
    size_t cmd_cnt = 0u, reloc_cnt = 0u;
    assert(rgds_recon_scene_cmds(
               scene_wire, sizeof(scene_wire),
               cmds, 4u, &cmd_cnt,
               mock_resolve_ptr, &rctx,
               relocs, 4u, &reloc_cnt) == RGDS_OK);
    assert(cmd_cnt == 2u && reloc_cnt == 1u);
    assert(cmds[0].w0 == 0x01000000u && (uintptr_t)cmds[0].w1 == (uintptr_t)room_buf);
    assert(cmds[1].w0 == 0x14000000u && cmds[1].w1 == 0u);
    assert(relocs[0].cmd_index == 0u && relocs[0].seg_addr == 0x02000040u && relocs[0].resolved_ptr == room_buf);

    /* Unterminated SceneCmd[] rejected */
    uint8_t bad_scene[16];
    write_be32(bad_scene + 0u, 0x01000000u);
    write_be32(bad_scene + 4u, 0x02000040u);
    write_be32(bad_scene + 8u, 0x04000000u);
    write_be32(bad_scene + 12u, 0x00000000u);
    assert(rgds_recon_scene_cmds(bad_scene, sizeof(bad_scene), cmds, 4u, &cmd_cnt, mock_resolve_ptr, &rctx, relocs, 4u, &reloc_cnt) == RGDS_ERR_INVALID_ARG);

    /* Path[] */
    uint8_t path_wire[16] = {0};
    path_wire[0] = 3u;
    path_wire[1] = 0xffu;
    write_be16(path_wire + 2u, (uint16_t)(int16_t)-1234);
    write_be32(path_wire + 4u, 0x02000040u);
    path_wire[8] = 4u;
    path_wire[9] = 0u;
    write_be16(path_wire + 10u, 1234u);
    write_be32(path_wire + 12u, 0x02000050u);
    rgds_path_t paths[2];
    size_t path_cnt = 0u;
    assert(rgds_recon_path_list(RGDS_GAME_FAMILY_OOT, path_wire, sizeof(path_wire), paths, 2u, &path_cnt, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(path_cnt == 2u && paths[0].count == 3u && paths[0].points == (rgds_vec3s_t*)room_buf);
    assert(paths[1].count == 4u && paths[1].points == (rgds_vec3s_t*)pts_buf);
    assert(paths[0].additional_path_index == 0 && paths[0].custom_value == 0);
    assert(rgds_recon_path_list(RGDS_GAME_FAMILY_MM, path_wire, sizeof(path_wire), paths, 2u, &path_cnt, mock_resolve_ptr, &rctx) == RGDS_OK);
    donor_mm_path_t ref_path;
    memset(&ref_path, 0, sizeof(ref_path));
    ref_path.count = 3;
    ref_path.additionalPathIndex = 0xff;
    ref_path.customValue = -1234;
    ref_path.points = room_buf;
    assert(!memcmp(&paths[0], &ref_path, sizeof(ref_path)));
    assert(paths[1].additional_path_index == 0 && paths[1].custom_value == 1234);
    path_cnt = 99;
    assert(rgds_recon_path_list(RGDS_GAME_FAMILY_MM, path_wire, sizeof(path_wire), paths, 1u, &path_cnt, mock_resolve_ptr, &rctx) == RGDS_ERR_RESOURCE_LIMIT && path_cnt == 99);
    assert(rgds_recon_path_list((rgds_game_family_t)99, path_wire, sizeof(path_wire), paths, 2u, &path_cnt, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);
    write_be32(path_wire + 12u, 0u);
    assert(rgds_recon_path_list(RGDS_GAME_FAMILY_MM, path_wire, sizeof(path_wire), NULL, 0u, &path_cnt, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);
    assert(rgds_recon_path_list(RGDS_GAME_FAMILY_OOT, path_wire, 12u, paths, 2u, &path_cnt, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);

    /* Cutscene */
    uint8_t cs_wire[12];
    write_be32(cs_wire + 0u, 0x00000001u);
    write_be32(cs_wire + 4u, 0x12345678u);
    write_be32(cs_wire + 8u, 0xFFFFFFFFu);
    uint32_t cs_out[3];
    size_t cs_cnt = 0u;
    assert(rgds_recon_cutscene(cs_wire, sizeof(cs_wire), cs_out, 3u, &cs_cnt) == RGDS_OK);
    assert(cs_cnt == 3u && cs_out[0] == 1u && cs_out[1] == 0x12345678u && cs_out[2] == 0xFFFFFFFFu);
    assert(rgds_recon_cutscene(cs_wire, 10u, cs_out, 3u, &cs_cnt) == RGDS_ERR_INVALID_ARG);
}

static void test_messages_oot_and_mm(rgds_arena_t* arena) {
    void* msg0_buf = rgds_arena_alloc(arena, 32u, 8u);
    void* msg1_buf = rgds_arena_alloc(arena, 32u, 8u);
    assert(msg0_buf && msg1_buf);

    mock_resolver_ctx_t rctx;
    memset(&rctx, 0, sizeof(rctx));
    rctx.targets[0] = (mock_target_t){0x07000010u, msg0_buf, 32u};
    rctx.targets[1] = (mock_target_t){0x07000020u, msg1_buf, 32u};
    rctx.count = 2u;

    uint8_t mt_wire[16] = {0};
    write_be16(mt_wire + 0u, 0x0001u);
    mt_wire[2] = 0x10u;
    write_be32(mt_wire + 4u, 0x07000010u);
    write_be16(mt_wire + 8u, 0x0002u);
    mt_wire[10] = 0x20u;
    write_be32(mt_wire + 12u, 0x07000020u);

    rgds_message_table_entry_t entries[2];
    size_t entry_cnt = 0u;
    assert(rgds_recon_message_table(mt_wire, sizeof(mt_wire), entries, 2u, &entry_cnt, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(entry_cnt == 2u);
    assert(entries[0].text_id == 0x0001u && entries[0].type_pos == 0x10u && entries[0].segment == (const char*)msg0_buf);
    assert(entries[1].text_id == 0x0002u && entries[1].type_pos == 0x20u && entries[1].segment == (const char*)msg1_buf);

    /* Actual donor NES formats; MM header/argument 0xBF is not END. */
    rgds_message_profile_t oot_prof, mm_prof;
    assert(rgds_message_profile_default(RGDS_GAME_FAMILY_OOT, &oot_prof) == RGDS_OK);
    assert(rgds_message_profile_default(RGDS_GAME_FAMILY_MM, &mm_prof) == RGDS_OK);
    assert(oot_prof.end_marker == 0x02u && oot_prof.header_bytes == 0u);
    assert(mm_prof.end_marker == 0xBFu && mm_prof.header_bytes == 11u);

    const uint8_t oot[] = {0x07u, 0x02u, 0x12u, 0x41u, 0x02u, 0xFFu};
    const uint8_t mm[] = {
        0xBFu, 0x02u, 0xBFu, 0, 0, 0, 0, 0, 0, 0, 0, /* 11-byte header */
        0x02u, 0x0Au, 0x0Cu, 0x41u, /* color, text speed, fairy count, text */
        0x14u, 0xBFu, /* SHIFT */
        0x1Bu, 0xBFu, 0x02u, /* BOX_BREAK_DELAYED */
        0x1Cu, 0x00u, 0xBFu, /* FADE */
        0x1Du, 0xBFu, 0x00u, /* FADE_SKIPPABLE */
        0x1Eu, 0xBFu, 0x00u, /* SFX */
        0x1Fu, 0x02u, 0xBFu, /* DELAY */
        0xC1u, 0x42u, 0xBFu, 0xFFu
    };
    uint8_t out_msg[64];
    size_t out_len = 0u;
    assert(rgds_recon_message_payload(oot, sizeof(oot), &oot_prof, out_msg, sizeof(out_msg), &out_len) == RGDS_OK);
    assert(out_len == 5u && !memcmp(oot, out_msg, out_len));
    assert(rgds_recon_message_payload(mm, sizeof(mm), &mm_prof, out_msg, sizeof(out_msg), &out_len) == RGDS_OK);
    assert(out_len == sizeof(mm)-1 && !memcmp(mm, out_msg, out_len));
    memset(out_msg, 0xCC, sizeof(out_msg)); out_len = 99;
    assert(rgds_recon_message_payload(mm, sizeof(mm), &mm_prof, out_msg, 4u, &out_len) == RGDS_ERR_RESOURCE_LIMIT);
    assert(out_msg[0] == 0xCC && out_len == 99);
    assert(rgds_recon_message_payload(mm, 11u, &mm_prof, out_msg, sizeof(out_msg), &out_len) == RGDS_ERR_INVALID_ARG);
    assert(rgds_recon_message_payload(mm, sizeof(mm)-2u, &mm_prof, out_msg, sizeof(out_msg), &out_len) == RGDS_ERR_INVALID_ARG);
    const uint8_t trunc_op[] = {0x15u, 0x01u, 0x02u};
    assert(rgds_recon_message_payload(trunc_op, sizeof(trunc_op), &oot_prof, out_msg, sizeof(out_msg), &out_len) == RGDS_ERR_INVALID_ARG);
    assert(out_msg[0] == 0xCC && out_len == 99);
    rgds_message_profile_t invalid = mm_prof;
    invalid.opcodes = NULL;
    assert(rgds_recon_message_payload(mm, sizeof(mm), &invalid, out_msg, sizeof(out_msg), &out_len) == RGDS_ERR_INVALID_ARG);
}

static void test_audio_prep(rgds_arena_t* arena) {
    /* AudioTable: 16B header + 2 * 16B entries = 48B */
    uint8_t at_wire[48];
    memset(at_wire, 0, sizeof(at_wire));
    write_be16(at_wire + 0u, 2u);
    write_be16(at_wire + 2u, 1u);
    write_be32(at_wire + 4u, 0x00123450u);
    write_be32(at_wire + 16u, 0x00001000u);
    write_be32(at_wire + 20u, 0x00000400u);
    at_wire[24] = 2u;
    at_wire[25] = 3u;
    write_be16(at_wire + 26u, 11u);
    write_be16(at_wire + 28u, 22u);
    write_be16(at_wire + 30u, 33u);
    write_be32(at_wire + 32u, 0x00002000u);
    write_be32(at_wire + 36u, 0x00000800u);

    rgds_audio_table_header_t at_hdr;
    rgds_audio_table_entry_t at_entries[2];
    size_t at_cnt = 0u;
    assert(rgds_recon_audio_table(at_wire, sizeof(at_wire), &at_hdr, at_entries, 2u, &at_cnt) == RGDS_OK);
    assert(at_hdr.num_entries == 2 && at_hdr.unk_medium_param == 1 && at_hdr.rom_addr == 0x00123450u);
    assert(at_cnt == 2u && at_entries[0].rom_addr == 0x1000u && at_entries[0].size == 0x400u);
    assert(at_entries[0].medium == 2 && at_entries[0].cache_policy == 3 && at_entries[0].short_data1 == 11);

    /* Negative AudioTable: num_entries exceeds buffer */
    write_be16(at_wire + 0u, 5u);
    assert(rgds_recon_audio_table(at_wire, sizeof(at_wire), &at_hdr, at_entries, 2u, &at_cnt) == RGDS_ERR_INVALID_ARG);

    /* SampleBank & Sequence (align 16) */
    uint8_t* aligned_buf = (uint8_t*)rgds_arena_alloc(arena, 64u, 16u);
    assert(aligned_buf != NULL && (((uintptr_t)aligned_buf & 15u) == 0u));
    const uint8_t blob[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    size_t out_bytes = 0u;
    assert(rgds_recon_sample_bank(blob, sizeof(blob), aligned_buf, 64u, &out_bytes) == RGDS_OK);
    assert(out_bytes == sizeof(blob) && memcmp(aligned_buf, blob, sizeof(blob)) == 0);
    assert(rgds_recon_sequence(blob, sizeof(blob), aligned_buf, 64u, &out_bytes) == RGDS_OK);
    assert(out_bytes == sizeof(blob));

    /* Negative: unaligned output buffer */
    assert(rgds_recon_sample_bank(blob, sizeof(blob), aligned_buf + 4u, 32u, &out_bytes) == RGDS_ERR_INVALID_ARG);
    assert(rgds_recon_sequence(blob, sizeof(blob), aligned_buf + 8u, 32u, &out_bytes) == RGDS_ERR_INVALID_ARG);

    /* SoundFont (align 16, 3 LP64 pointers) */
    void* inst_buf = rgds_arena_alloc(arena, 32u, 16u);
    void* drum_buf = rgds_arena_alloc(arena, 32u, 16u);
    void* sfx_buf = rgds_arena_alloc(arena, 32u, 16u);
    assert(inst_buf && drum_buf && sfx_buf);

    mock_resolver_ctx_t rctx;
    memset(&rctx, 0, sizeof(rctx));
    rctx.targets[0] = (mock_target_t){0x08000100u, inst_buf, 32u};
    rctx.targets[1] = (mock_target_t){0x08000200u, drum_buf, 32u};
    rctx.targets[2] = (mock_target_t){0x08000300u, sfx_buf, 32u};
    rctx.count = 3u;

    uint8_t sf_wire[20] = {0};
    sf_wire[0] = 4u;
    sf_wire[1] = 2u;
    sf_wire[2] = 1u;
    sf_wire[3] = 2u;
    write_be16(sf_wire + 4u, 3u);
    write_be32(sf_wire + 8u, 0x08000100u);
    write_be32(sf_wire + 12u, 0x08000200u);
    write_be32(sf_wire + 16u, 0x08000300u);

    rgds_soundfont_t sf;
    assert(rgds_recon_soundfont(sf_wire, sizeof(sf_wire), &sf, mock_resolve_ptr, &rctx) == RGDS_OK);
    assert(sf.num_instruments == 4u && sf.num_drums == 2u && sf.num_sfx == 3u);
    assert(sf.instruments == (void**)inst_buf && sf.drums == (void**)drum_buf && sf.sound_effects == sfx_buf);
    assert(rgds_recon_soundfont(sf_wire, 19u, &sf, mock_resolve_ptr, &rctx) == RGDS_ERR_INVALID_ARG);
}

int main(void) {
    test_lp64_sizes_and_alignments();

    rgds_runtime_ctx_t* ctx = rgds_runtime_create();
    assert(ctx != NULL);
    assert(rgds_memory_init(ctx) == RGDS_OK);

    rgds_arena_t* arena = NULL;
    assert(rgds_arena_create(ctx, "recon_game_test", 65536u, &arena) == RGDS_OK);
    assert(arena != NULL);

    test_collision_header(arena);
    test_skeleton_and_limbs(arena);
    test_animations(arena);
    test_scene_path_cutscene(arena);
    test_messages_oot_and_mm(arena);
    test_audio_prep(arena);

    rgds_memory_shutdown(ctx);
    rgds_runtime_destroy(ctx);
    printf("test_p2_3_recon_game PASS\n");
    return 0;
}
