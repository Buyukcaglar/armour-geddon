/* The hand-written functions that replace recompiled ones, by entry address. */
#include "native.h"

void native_lzss_decompress(void), native_read_controls(void), native_load_packed(void);
void native_file_load(void), native_file_save(void), native_file_create(void), native_file_open(void);
void native_file_write(void), native_file_read(void), native_file_close(void), native_motor_off(void);
void native_cached_load(void), native_cache_store(void), native_cache_fetch(void), native_to_upper(void);
void native_drive_ready(void), native_ems_detect(void), native_cache_free(void), native_ems_map(void);
void native_load_picture_11(void), native_load_picture_10(void), native_load_picture_01(void);
void native_load_picture_00(void), native_load_screen_art(void), native_load_cockpit(void), native_clear_buffer(void);
void native_screen_tables(void), native_floppies(void);
void native_mouse_init(void);
void native_set_left(void), native_set_right(void), native_set_middle(void), native_read_buttons(void);
void native_poll_buttons(void);
void native_move_x(void), native_move_y(void), native_step_right(void), native_step_left(void);
void native_step_down(void), native_step_up(void), native_hit_region(void);
void native_drv_print_char(void), native_drv_copy_page(void),
    native_drv_show_page(void), native_drv_recolour(void), native_drv_detect(void), native_drv_set_mode(void),
    native_drv_ega_palette(void), native_drv_pointer_init(void), native_drv_dither_table(void),
    native_drv_flip(void), native_drv_page0(void), native_drv_read_page(void), native_drv_convert(void),
    native_drv_hide_pointer(void), native_drv_show_pointer(void), native_drv_copy_rows(void),
    native_drv_copy_rect(void), native_drv_char8(void), native_drv_char4(void), native_drv_clear_lower(void),
    native_drv_sprite(void), native_drv_sprite_masked(void), native_drv_clear_view(void),
    native_drv_pointer_shape(void), native_drv_copy_page_pointer(void), native_drv_plot(void),
    native_drv_plot_behind(void), native_drv_clear_rows(void), native_drv_status_light(void),
    native_drv_clear_bar(void), native_drv_compass(void), native_drv_readout_a(void),
    native_drv_readout_speed(void), native_drv_static(void);
void native_small_text(void), native_small_string(void), native_colour_byte(void);
void native_big_text(void), native_hide_flip_twice(void);
void native_palette_flag_clear(void);
void native_item_record(void), native_vehicle_record(void), native_item_details(void), native_fresh_press(void);
void native_steering_off(void), native_steering_on(void);
void native_unhook_keys(void), native_clear_d73a(void), native_point_d73a(void), native_thunk_88C0(void);
void native_two_digits(void);
void native_clip_right(void), native_clip_left(void), native_clip_top(void), native_clip_bottom(void);
void native_turn_towards(void), native_project(void), native_limit_ease(void), native_held_key(void);
void native_spare_empty(void), native_spare_clear(void), native_spare_ptr(void);
void native_thunk_B322(void),
    native_thunk_A381(void),
    native_thunk_9EA4(void), native_thunk_A113(void), native_thunk_9C2E(void),
    native_thunk_9A10(void), native_thunk_9440(void), native_thunk_C5E0(void), native_thunk_6080(void),
    native_thunk_4BAE(void);
void native_clear_vehicles(void), native_controls_menu(void), native_controls_play(void), native_view_1adc(void),
    native_view_1af2(void), native_view_1b1e(void), native_show_picture(void), native_item_sprite(void),
    native_set_text_ptr(void);
void native_matrix_apply(void), native_matrix_apply_fix(void), native_matrix_apply_t(void), native_normalise(void),
    native_normalise_apply(void), native_reduce(void), native_shift_apply(void), native_z_axis(void), native_yaw_matrix(void),
    native_angles_matrix(void), native_pitch_matrix(void), native_div32(void);
void native_clock_tick(void);
void native_apply_yz(void), native_clip_lerp(void), native_loader_1358(void), native_loader_0fd4(void),
    native_loader_0e80(void), native_bridge_bp(void);
void native_hour_colours(void), native_minute_colours(void), native_install_colours(void),
    native_colours_now(void), native_sky_update(void), native_frame_colours(void);
void native_clear_pending(void), native_none_found(void), native_run_pending(void);
void native_sound_service(void), native_sound_load(void), native_sound_effect(void), native_effect_5(void),
    native_effect_9(void), native_effect_4(void);
void native_alloc_bytes(void), native_print_string(void), native_print_byte(void);
void enhanced_probe_polygon_start(void), enhanced_probe_project(void), enhanced_probe_polygon(void);
void enhanced_probe_dot_3d(void), enhanced_probe_post_3d(void), enhanced_probe_dot(void);
void modeswitch_probe_sync(void), modeswitch_probe_screen(void), modeswitch_probe_board(void);
void enhanced_probe_fill_start(void), enhanced_probe_line_3d(void), enhanced_probe_line(void), enhanced_probe_copy(void);
void enhanced_probe_page_fill(void);
void native_film_unpack(void);
void fix_probe_launch_count_esdi(void), fix_probe_launch_count_unit(void);

const Native game_natives[] = {
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x7EEC, native_lzss_decompress, RET_NEAR, "lzss_decompress"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3DD6, native_read_controls, RET_NEAR, "read_controls"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x6A33, native_load_packed, RET_FAR, "load_packed"},
    /* the plain file layer (files.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0DE0, native_file_load, RET_NEAR, "file_load"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0DE9, native_file_save, RET_NEAR, "file_save"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0DF2, native_file_create, RET_NEAR, "file_create"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0E17, native_file_open, RET_NEAR, "file_open"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0E3A, native_file_write, RET_NEAR, "file_write"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0E68, native_file_read, RET_NEAR, "file_read"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0E92, native_file_close, RET_NEAR, "file_close"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0EB0, native_motor_off, RET_NEAR, "motor_off"},
    /* the resource cache (cache.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0F4A, native_cached_load, RET_NEAR, "cached_load"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0F75, native_cache_store, RET_NEAR, "cache_store"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0FE9, native_cache_fetch, RET_NEAR, "cache_fetch"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1035, native_to_upper, RET_NEAR, "to_upper"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1061, native_drive_ready, RET_NEAR, "drive_ready"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x109B, native_ems_detect, RET_NEAR, "ems_detect"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1105, native_cache_free, RET_NEAR, "cache_free"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x112A, native_ems_map, RET_NEAR, "ems_map"},
    /* loading pictures (pictures.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0C6A, native_load_picture_11, RET_NEAR, "load_picture_11"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0C6F, native_load_picture_10, RET_NEAR, "load_picture_10"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0C74, native_load_picture_01, RET_NEAR, "load_picture_01"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0C79, native_load_picture_00, RET_NEAR, "load_picture_00"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0CFD, native_load_screen_art, RET_NEAR, "load_screen_art"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0D8E, native_load_cockpit, RET_NEAR, "load_cockpit"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0F1E, native_clear_buffer, RET_NEAR, "clear_buffer"},
    /* start-up helpers (hardware.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0EC5, native_screen_tables, RET_NEAR, "screen_tables"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1042, native_floppies, RET_NEAR, "floppies"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x113E, native_mouse_init, RET_NEAR, "mouse_init"},
    /* the fire buttons (buttons.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1156, native_set_left, RET_NEAR, "set_left"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x115D, native_set_right, RET_NEAR, "set_right"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1164, native_set_middle, RET_NEAR, "set_middle"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x116B, native_poll_buttons, RET_NEAR, "poll_buttons"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1177, native_read_buttons, RET_NEAR, "read_buttons"},
    /* the mouse pointer (pointer.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x123E, native_move_x, RET_NEAR, "move_x"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1252, native_move_y, RET_NEAR, "move_y"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1266, native_step_right, RET_NEAR, "step_right"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x127E, native_step_left, RET_NEAR, "step_left"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x128A, native_step_down, RET_NEAR, "step_down"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1297, native_step_up, RET_NEAR, "step_up"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x12AC, native_hit_region, RET_NEAR, "hit_region"},
    /* the video driver wrappers (driver.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07AA, native_drv_print_char, RET_NEAR, "drv_print_char"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07F2, native_drv_copy_page, RET_NEAR, "drv_copy_page"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x080F, native_drv_show_page, RET_NEAR, "drv_show_page"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0678, native_drv_recolour, RET_NEAR, "drv_recolour"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x06D0, native_drv_detect, RET_NEAR, "drv_detect"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x06D6, native_drv_set_mode, RET_NEAR, "drv_set_mode"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x06DC, native_drv_ega_palette, RET_NEAR, "drv_ega_palette"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0608, native_drv_pointer_init, RET_NEAR, "drv_pointer_init"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x05C1, native_drv_dither_table, RET_NEAR, "drv_dither_table"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0784, native_drv_flip, RET_NEAR, "drv_flip"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07A3, native_drv_page0, RET_NEAR, "drv_page0"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07B0, native_drv_read_page, RET_NEAR, "drv_read_page"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07F8, native_drv_convert, RET_NEAR, "drv_convert"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0752, native_drv_hide_pointer, RET_NEAR, "drv_hide_pointer"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0764, native_drv_show_pointer, RET_NEAR, "drv_show_pointer"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x071D, native_drv_copy_rows, RET_NEAR, "drv_copy_rows"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x06E2, native_drv_copy_rect, RET_NEAR, "drv_copy_rect"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x067E, native_drv_char8, RET_NEAR, "drv_char8"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x06A5, native_drv_char4, RET_NEAR, "drv_char4"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x064A, native_drv_clear_lower, RET_NEAR, "drv_clear_lower"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0624, native_drv_sprite, RET_NEAR, "drv_sprite"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0628, native_drv_sprite_masked, RET_NEAR, "drv_sprite_masked"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x060E, native_drv_clear_view, RET_NEAR, "drv_clear_view"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x05ED, native_drv_pointer_shape, RET_NEAR, "drv_pointer_shape"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x05DF, native_drv_copy_page_pointer, RET_NEAR, "drv_copy_page_pointer"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x05C7, native_drv_plot, RET_NEAR, "drv_plot"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x05D3, native_drv_plot_behind, RET_NEAR, "drv_plot_behind"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x059C, native_drv_clear_rows, RET_NEAR, "drv_clear_rows"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x05A9, native_drv_status_light, RET_NEAR, "drv_status_light"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x058B, native_drv_clear_bar, RET_NEAR, "drv_clear_bar"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0556, native_drv_compass, RET_NEAR, "drv_compass"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0521, native_drv_readout_a, RET_NEAR, "drv_readout_a"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x054D, native_drv_readout_speed, RET_NEAR, "drv_readout_speed"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0514, native_drv_static, RET_NEAR, "drv_static"},
    /* the equipment screen (equipment.c) and input state */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x364A, native_item_record, RET_NEAR, "item_record"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3658, native_vehicle_record, RET_NEAR, "vehicle_record"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3666, native_item_details, RET_NEAR, "item_details"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3B9E, native_fresh_press, RET_NEAR, "fresh_press"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3D09, native_steering_off, RET_NEAR, "steering_off"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3D15, native_steering_on, RET_NEAR, "steering_on"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x40C4, native_clear_vehicles, RET_NEAR, "clear_vehicles"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x01DF, native_unhook_keys, RET_NEAR, "unhook_keys"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xF846, native_clear_d73a, RET_NEAR, "clear_d73a"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFA54, native_point_d73a, RET_NEAR, "point_d73a"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xF83E, native_thunk_88C0, RET_NEAR, "thunk_88C0"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xB912, native_two_digits, RET_NEAR, "two_digits"},
    /* clipping to the view (clip.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x6FD4, native_clip_right, RET_NEAR, "clip_right"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x6EC9, native_clip_left, RET_NEAR, "clip_left"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x70DA, native_clip_top, RET_NEAR, "clip_top"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x71CD, native_clip_bottom, RET_NEAR, "clip_bottom"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xA185, native_turn_towards, RET_NEAR, "turn_towards"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x732F, native_project, RET_NEAR, "project"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xD23C, native_limit_ease, RET_NEAR, "limit_ease"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xB252, native_held_key, RET_NEAR, "held_key"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFAB2, native_spare_empty, RET_NEAR, "spare_empty"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFACC, native_spare_clear, RET_NEAR, "spare_clear"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFAD7, native_spare_ptr, RET_NEAR, "spare_ptr"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x44E1, native_controls_menu, RET_NEAR, "controls_menu"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x44F6, native_controls_play, RET_NEAR, "controls_play"},
    /* screen helpers (screens.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x170C, native_view_1adc, RET_NEAR, "view_1adc"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1714, native_view_1af2, RET_NEAR, "view_1af2"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x172E, native_view_1b1e, RET_NEAR, "view_1b1e"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x2006, native_show_picture, RET_NEAR, "show_picture"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3AB1, native_item_sprite, RET_NEAR, "item_sprite"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x4545, native_set_text_ptr, RET_NEAR, "set_text_ptr"},
    /* vector maths (vector.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x62A1, native_matrix_apply, RET_NEAR, "matrix_apply"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xDE4E, native_matrix_apply_fix, RET_NEAR, "matrix_apply_fix"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xDF02, native_matrix_apply_t, RET_NEAR, "matrix_apply_t"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x5F3F, native_normalise, RET_NEAR, "normalise"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x67A5, native_normalise_apply, RET_NEAR, "normalise_apply"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xD61C, native_div32, RET_NEAR, "div32"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3FD1, native_clock_tick, RET_NEAR, "clock_tick"},
    /* the time of day's colours (daylight.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x5325, native_hour_colours, RET_NEAR, "hour_colours"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x5364, native_colours_now, RET_NEAR, "colours_now"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x5383, native_minute_colours, RET_NEAR, "minute_colours"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x543F, native_install_colours, RET_NEAR, "install_colours"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x5469, native_sky_update, RET_NEAR, "sky_update"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x5488, native_frame_colours, RET_NEAR, "frame_colours"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x6998, native_apply_yz, RET_NEAR, "apply_yz"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x72D7, native_clip_lerp, RET_NEAR, "clip_lerp"},
    /* calls between 0800 and 1BAA (bridges.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xE24E, native_loader_1358, RET_NEAR, "loader_1358"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xE254, native_loader_0fd4, RET_NEAR, "loader_0fd4"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xE25A, native_loader_0e80, RET_NEAR, "loader_0e80"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xE268, native_bridge_bp, RET_FAR, "bridge_bp"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xE454, native_thunk_6080, RET_NEAR, "thunk_6080"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xCCD3, native_thunk_4BAE, RET_NEAR, "thunk_4BAE"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFA5D, native_thunk_B322, RET_NEAR, "thunk_B322"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFA8D, native_thunk_9EA4, RET_NEAR, "thunk_9EA4"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFA93, native_thunk_A113, RET_NEAR, "thunk_A113"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFA99, native_thunk_9C2E, RET_NEAR, "thunk_9C2E"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFAA5, native_thunk_9A10, RET_NEAR, "thunk_9A10"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFAAB, native_thunk_9440, RET_NEAR, "thunk_9440"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xFAE0, native_thunk_C5E0, RET_NEAR, "thunk_C5E0"},
    /* the object list (objects.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x573C, native_clear_pending, RET_NEAR, "clear_pending"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x574C, native_none_found, RET_NEAR, "none_found"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x5F08, native_run_pending, RET_NEAR, "run_pending"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1B19, native_angles_matrix, RET_NEAR, "angles_matrix"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x193D, native_pitch_matrix, RET_NEAR, "pitch_matrix"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xDFDA, native_yaw_matrix, RET_NEAR, "yaw_matrix"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xDEA9, native_z_axis, RET_NEAR, "z_axis"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x6134, native_reduce, RET_NEAR, "reduce"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x6241, native_shift_apply, RET_NEAR, "shift_apply"},
    /* sound requests (sound.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1679, native_sound_service, RET_NEAR, "sound_service"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x16A2, native_sound_load, RET_NEAR, "sound_load"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x16F0, native_sound_effect, RET_NEAR, "sound_effect"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3547, native_effect_5, RET_NEAR, "effect_5"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x354C, native_effect_9, RET_NEAR, "effect_9"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3551, native_effect_9, RET_NEAR, "effect_9b"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3556, native_effect_4, RET_NEAR, "effect_4"},
    /* start-up memory and messages (console.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x02CC, native_alloc_bytes, RET_NEAR, "alloc_bytes"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x02DC, native_print_string, RET_NEAR, "print_string"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x02EA, native_print_byte, RET_NEAR, "print_byte"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x09F7, native_palette_flag_clear, RET_NEAR, "palette_flag_clear"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x12A3, native_hide_flip_twice, RET_NEAR, "hide_flip_twice"},
    /* text in the 8x8 and the small font (text.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x344A, native_big_text, RET_NEAR, "big_text"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x454A, native_small_text, RET_NEAR, "small_text"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x4552, native_small_string, RET_NEAR, "small_string"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x4653, native_colour_byte, RET_NEAR, "colour_byte"},
    /* fixes of the original's bugs (fixes.c) */
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x9FCF, fix_probe_launch_count_esdi, RET_PROBE, "fix_launch_count_9fcf"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0xA3C7, fix_probe_launch_count_unit, RET_PROBE, "fix_launch_count_a3c7"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0xA73C, fix_probe_launch_count_unit, RET_PROBE, "fix_launch_count_a73c"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0xB313, fix_probe_launch_count_unit, RET_PROBE, "fix_launch_count_b313"},
    /* FILM: unpacking a film without emulated time (film.c) */
    {&recomp_program_film, 0x0800u << 16 | 0x04D1, native_film_unpack, RET_NEAR, "film_unpack"},
    /* enhanced mode (enhanced.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x73C9, enhanced_probe_polygon_start, RET_PROBE, "probe_polygon_3d"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x65B1, enhanced_probe_polygon_start, RET_PROBE, "probe_polygon_2d"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x748C, enhanced_probe_project, RET_PROBE, "probe_project"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x752A, enhanced_probe_polygon, RET_PROBE, "probe_polygon_front"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x77E4, enhanced_probe_polygon, RET_PROBE, "probe_polygon_back"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x7AE2, enhanced_probe_fill_start, RET_PROBE, "probe_fill_start"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x830F, enhanced_probe_line_3d, RET_PROBE, "probe_line_3d"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x833A, enhanced_probe_line, RET_PROBE, "probe_line"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x86E1, enhanced_probe_dot, RET_PROBE, "probe_dot"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x5E36, enhanced_probe_dot_3d, RET_PROBE, "probe_dot_3d"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x5E74, enhanced_probe_post_3d, RET_PROBE, "probe_post_3d"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0705, enhanced_probe_copy, RET_PROBE, "probe_copy"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x0661, enhanced_probe_page_fill, RET_PROBE, "probe_page_fill_0661"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07BB, enhanced_probe_page_fill, RET_PROBE, "probe_page_fill_07bb"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07D8, enhanced_probe_page_fill, RET_PROBE, "probe_page_fill_07d8"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07E0, enhanced_probe_page_fill, RET_PROBE, "probe_page_fill_07e0"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x07EC, enhanced_probe_page_fill, RET_PROBE, "probe_page_fill_07ec"},
    /* EGA/VGA switching (modeswitch.c) */
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x11FE, modeswitch_probe_sync, RET_PROBE, "probe_sync"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1339, modeswitch_probe_screen, RET_PROBE, "probe_screen_1339"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x1EAD, modeswitch_probe_screen, RET_PROBE, "probe_screen_1ead"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x2021, modeswitch_probe_screen, RET_PROBE, "probe_screen_2021"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x25E3, modeswitch_probe_screen, RET_PROBE, "probe_screen_25e3"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x263A, modeswitch_probe_screen, RET_PROBE, "probe_screen_263a"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x2853, modeswitch_probe_screen, RET_PROBE, "probe_screen_2853"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x2E18, modeswitch_probe_screen, RET_PROBE, "probe_screen_2e18"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x2EDA, modeswitch_probe_screen, RET_PROBE, "probe_screen_2eda"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x3191, modeswitch_probe_screen, RET_PROBE, "probe_screen_3191"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0x941D, modeswitch_probe_screen, RET_PROBE, "probe_screen_941d"},
    {&recomp_program_armour, (uint32_t)SEG_MAIN << 16 | 0xF360, modeswitch_probe_screen, RET_PROBE, "probe_screen_f360"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x5425, modeswitch_probe_board, RET_PROBE, "probe_board_5425"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x54D2, modeswitch_probe_board, RET_PROBE, "probe_board_54d2"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x547B, modeswitch_probe_board, RET_PROBE, "probe_board_547b"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x5580, modeswitch_probe_board, RET_PROBE, "probe_board_5580"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x5529, modeswitch_probe_board, RET_PROBE, "probe_board_5529"},
    {&recomp_program_armour, (uint32_t)SEG_LOADER << 16 | 0x55D7, modeswitch_probe_board, RET_PROBE, "probe_board_55d7"},
};
const unsigned game_native_count = sizeof game_natives / sizeof game_natives[0];
