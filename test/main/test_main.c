/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_main.c
 * @brief Unity test runner for P4MiniShell unit tests.
 *
 * Runs all registered test suites and reports results via the
 * standard Unity output format. Tests are designed to be
 * deterministic and run without hardware dependencies.
 */

#include "unity.h"
#include "shell.h"
#include "batch.h"
#include <stdio.h>

/* Forward declarations for all test suites */
extern void test_shell_parser_split_args(void);
extern void test_shell_parser_trim(void);
extern void test_shell_parser_count_args(void);
extern void test_shell_parser_text_equals(void);
extern void test_shell_parser_percentage_parse(void);
extern void test_shell_abort_initially_clear(void);
extern void test_shell_abort_request_and_clear(void);
extern void test_shell_command_busy_tracks(void);
extern void test_redirect_capture_nested(void);
extern void test_shell_parser_echo_glued(void);

extern void test_breadcrumb_format_full(void);
extern void test_breadcrumb_format_empty(void);
extern void test_breadcrumb_format_truncates(void);
extern void test_breadcrumb_format_null_out(void);

extern void test_os_parse_area_and_bare(void);
extern void test_os_parse_case_insensitive(void);
extern void test_os_parse_ver_no_mode(void);
extern void test_os_parse_pwr_status(void);
extern void test_os_pwr_rejects_list_and_free(void);
extern void test_os_parse_rejects_unknown_area(void);
extern void test_os_parse_rejects_bad_mode(void);
extern void test_os_parse_rejects_duplicate_mode(void);
extern void test_os_parse_rejects_missing_argv(void);
extern void test_os_mode_allows_matrix(void);
extern void test_os_area_names(void);
extern void test_os_status_names(void);
extern void test_os_format_field_basic(void);
extern void test_os_format_field_unavailable(void);
extern void test_os_format_field_null_value(void);
extern void test_os_format_field_sanitizes(void);
extern void test_os_format_field_truncation_is_explicit(void);
extern void test_os_format_field_bad_args(void);
extern void test_os_format_status_ok(void);
extern void test_os_format_status_unavailable(void);
extern void test_os_format_status_invalid_area(void);

extern void test_mcp_build_request_basic(void);
extern void test_mcp_build_request_no_params(void);
extern void test_mcp_build_request_truncates(void);
extern void test_mcp_build_request_rejects_empty(void);
extern void test_mcp_init_defaults(void);

extern void test_shell_history_store(void);
extern void test_shell_history_recall(void);
extern void test_shell_history_password_mask(void);
extern void test_shell_format_command_masks_password(void);
extern void test_shell_format_command_passthrough(void);
extern void test_shell_format_command_handles_null(void);

extern void test_shell_prompt_template_roundtrip(void);
extern void test_shell_prompt_metacharacters(void);
extern void test_shell_prompt_path_expansion(void);
extern void test_shell_title_roundtrip(void);
extern void test_shell_title_truncates(void);
extern void test_shell_key_wait_state(void);

extern void test_shell_quoting_find_unquoted(void);
extern void test_shell_quoting_unescape(void);
extern void test_shell_quoting_split_args(void);
extern void test_shell_chain_split(void);
extern void test_shell_chain_parens(void);
extern void test_shell_chain_while_guard(void);
extern void test_shell_group_match(void);
extern void test_shell_group_depth(void);

extern void test_pipe_detection_agreement(void);
extern void test_redirection_quote_awareness(void);
extern void test_chain_pipe_vs_chain_under_quotes(void);
extern void test_chain_single_quote_protection(void);
extern void test_chain_truncation_with_pipes(void);
extern void test_chain_empty_and_whitespace(void);
extern void test_find_unquoted_pipe(void);
extern void test_redirect_target_kind(void);
extern void test_redirect_parse_missing_target(void);
extern void test_redirect_parse_handle_prefix(void);
extern void test_guard_command_detection(void);

extern void test_storage_format_size(void);
extern void test_storage_wildcard_match(void);
extern void test_storage_paths_are_same(void);
extern void test_storage_path_helpers(void);

extern void test_hex_row_full(void);
extern void test_hex_row_short(void);
extern void test_hex_row_rejects(void);
extern void test_debug_parse_hex_addr(void);
extern void test_debug_parse_hex_byte(void);
extern void test_debug_addr_guards(void);
extern void test_volume_of_vfs_path(void);
extern void test_mbr_decode_rejects(void);
extern void test_mbr_decode_entries(void);

extern void test_certs_der_to_pem_roundtrip(void);
extern void test_certs_der_to_pem_rejects(void);

extern void test_portal_html_escape_plain(void);
extern void test_portal_html_escape_entities(void);
extern void test_portal_html_escape_truncates(void);

extern void test_findstr_regex_literal(void);
extern void test_findstr_regex_case(void);
extern void test_findstr_regex_anchors(void);
extern void test_findstr_regex_dot_and_star(void);
extern void test_findstr_regex_class(void);
extern void test_findstr_regex_escapes(void);
extern void test_findstr_match_literal(void);
extern void test_findstr_match_switches(void);
extern void test_findstr_match_regex(void);

extern void test_comp_identical(void);
extern void test_comp_byte_difference(void);
extern void test_comp_length_difference(void);
extern void test_comp_case(void);
extern void test_comp_mid_buffer_difference(void);

extern void test_task_sort_by_name(void);
extern void test_task_sort_by_cpu(void);
extern void test_task_sort_by_stack(void);
extern void test_task_sort_by_priority(void);
extern void test_task_sort_by_state(void);
extern void test_task_sort_name_tie_break(void);
extern void test_task_sort_null_safe(void);

extern void test_tmgr_pool_config(void);
extern void test_tmgr_priority_bounds(void);
extern void test_tmgr_event_names(void);
extern void test_tmgr_clamp_priority(void);
extern void test_tmgr_parse_absolute(void);
extern void test_tmgr_parse_relative(void);
extern void test_tmgr_parse_rejects(void);

extern void test_assoc_normalize_ext(void);
extern void test_assoc_normalize_ext_bounds(void);
extern void test_assoc_split_arg(void);

extern void test_batch_expr_literals(void);
extern void test_batch_expr_arithmetic(void);
extern void test_batch_expr_bitwise(void);
extern void test_batch_expr_variables(void);
extern void test_batch_expr_bracket_names(void);
extern void test_batch_expr_errors(void);
extern void test_batch_expr_comparisons(void);
extern void test_batch_expr_logical(void);
extern void test_batch_label_is_line(void);
extern void test_batch_label_extract(void);
extern void test_batch_on_parse(void);
extern void test_batch_on_select(void);
extern void test_batch_on_dispatch_selection(void);

extern void test_variable_expansion_env_var(void);
extern void test_variable_expansion_empty_name(void);
extern void test_variable_expansion_single_quotes(void);
extern void test_variable_expansion_caret_escape(void);
extern void test_variable_expansion_multiple(void);
extern void test_variable_expansion_pseudo_vars(void);
extern void test_variable_expansion_errorlevel(void);
extern void test_variable_expansion_output_truncated(void);
extern void test_variable_expansion_null_input(void);
extern void test_variable_expansion_null_output(void);
extern void test_variable_expansion_no_batch_frame(void);
extern void test_variable_expansion_tilde_modifiers(void);
extern void test_variable_expansion_substring(void);
extern void test_variable_expansion_replace(void);
extern void test_variable_expansion_for_loop_var(void);
extern void test_variable_expansion_array_names(void);
extern void test_variable_expansion_delayed(void);
extern void test_variable_expansion_delayed_scope(void);
extern void test_variable_expansion_err_level_vars(void);
extern void test_variable_expansion_system_slots(void);
extern void test_variable_numeric_names_rejected(void);
extern void test_variable_virtual_names_not_stored(void);
extern void test_batch_forl_parse(void);
extern void test_batch_while_keywords(void);
extern void test_batch_fora_collect(void);
extern void test_batch_switch_select(void);
extern void test_batch_shift_parse_start(void);
extern void test_batch_forf_option_defaults(void);
extern void test_batch_str_split_and_bounded_random(void);

extern void test_debug_log_push_and_read(void);
extern void test_debug_log_warning_count(void);
extern void test_debug_log_error_does_not_increment_warning(void);
extern void test_debug_log_info_does_not_increment_warning(void);
extern void test_debug_log_ring_overflow(void);
extern void test_debug_log_push_null(void);
extern void test_debug_get_entry_order_and_range(void);
extern void test_debug_event_push_and_get(void);
extern void test_debug_ring_overflow(void);
extern void test_debug_reset_clears_sequence(void);
extern void test_debug_format_bare_and_txt(void);
extern void test_debug_format_csv_escapes(void);
extern void test_debug_format_json(void);
extern void test_debug_format_null_safety(void);
extern void test_debug_severity_labels(void);
extern void test_debug_trace_switch(void);
extern void test_debug_hex_parsers(void);
extern void test_wifi_state_transitions(void);
extern void test_wifi_mutex(void);

extern void test_ansi_format_basic(void);
extern void test_ansi_format_colors(void);
extern void test_ansi_strip_to_plain(void);
extern void test_ansi_format_width_flags(void);
extern void test_ansi_to_lvgl_recolor(void);
extern void test_ansi_image_ramp(void);
extern void test_ansi_csi_trailing_complete(void);
extern void test_ansi_csi_trailing_split(void);
extern void test_ansi_osc8_strip(void);

extern void test_config_get_simple(void);
extern void test_config_get_case_and_spacing(void);
extern void test_config_get_comments_and_absent(void);
extern void test_config_get_prefix_does_not_match(void);
extern void test_config_upsert_replaces_existing(void);
extern void test_config_upsert_appends_when_absent(void);
extern void test_config_upsert_dedupes_multiple_lines(void);
extern void test_config_upsert_into_empty(void);
extern void test_config_upsert_overflow_refused(void);
extern void test_config_remove_existing(void);
extern void test_config_remove_absent(void);
extern void test_config_remove_multiple(void);
extern void test_config_remove_last_line_no_newline(void);

extern void test_editor_osk_key_from_label(void);
extern void test_editor_key_from_usb_spell(void);
extern void test_editor_spell_tokenizer(void);
extern void test_editor_spell_user_validation(void);
extern void test_editor_spell_ignore_session(void);
extern void test_editor_spell_user_list_empty(void);
extern void test_editor_cursor_word(void);
extern void test_editor_link_under_cursor(void);
extern void test_editor_word_count(void);
extern void test_editor_new_doc(void);
extern void test_editor_insert_and_cursor(void);
extern void test_editor_newline_split_and_join(void);
extern void test_editor_delete_forward(void);
extern void test_editor_overwrite_toggle(void);
extern void test_editor_delete_line_and_eol(void);
extern void test_editor_doc_home_end(void);
extern void test_editor_find_next(void);
extern void test_editor_replace_next(void);
extern void test_editor_undo_redo(void);
extern void test_editor_selection(void);
extern void test_editor_selection_copy_lf(void);
extern void test_editor_selection_copy_crlf(void);
extern void test_editor_set_path(void);
extern void test_editor_paste_multiline(void);
extern void test_editor_lex_batch(void);
extern void test_editor_lex_markdown(void);
extern void test_editor_lex_html(void);
extern void test_editor_html_comment_toggle(void);
extern void test_editor_lex_json(void);
extern void test_editor_replace_all(void);
extern void test_editor_comment_toggle(void);
extern void test_editor_match_jump(void);
extern void test_editor_undo_restores_clean(void);
extern void test_editor_newline_auto_indent(void);
extern void test_editor_newline_on_empty_doc(void);
extern void test_editor_selection_delete_empty_start(void);
extern void test_editor_word_nav_empty_line(void);
extern void test_editor_line_cap_bounded(void);
extern void test_editor_undo_redo_empty_last_line(void);
extern void test_editor_find_wrap_boundary(void);
extern void test_editor_undo_ring_wrap_free(void);
extern void test_editor_selection_delete_multirow_tail(void);
extern void test_editor_format_line_number(void);
extern void test_editor_csv_renders_as_plain_lines(void);
extern void test_editor_csv_extension_is_plain(void);

extern void test_keyboard_mode_names(void);
extern void test_keyboard_mode_parse(void);
extern void test_keyboard_capability_mapping(void);
extern void test_keyboard_osk_dedup(void);

extern void test_calc_arithmetic(void);
extern void test_calc_power_and_mod(void);
extern void test_calc_hex_literals(void);
extern void test_calc_math_functions(void);
extern void test_calc_trig_degrees(void);
extern void test_calc_trig_radians(void);
extern void test_calc_math_errors(void);
extern void test_calc_new_math_functions(void);
extern void test_calc_new_math_errors(void);
extern void test_calc_string_functions(void);
extern void test_calc_string_numbers(void);
extern void test_calc_string_errors(void);
extern void test_calc_instr(void);
extern void test_calc_base_and_units(void);
extern void test_calc_env_variables(void);
extern void test_calc_command_assignment(void);
extern void test_calc_pol_rec_side_effects(void);
extern void test_calc_random(void);
extern void test_calc_format_number(void);
extern void test_calc_syntax_errors(void);
extern void test_calc_financial_tvm(void);
extern void test_calc_financial_npv_irr(void);
extern void test_calc_financial_depreciation(void);
extern void test_calc_financial_errors(void);
extern void test_calc_dates(void);
extern void test_calc_date_today_roundtrip(void);
extern void test_calc_date_errors(void);
extern void test_import_vcf_prop_split_plain(void);
extern void test_import_vcf_prop_split_params(void);
extern void test_import_vcf_prop_split_group(void);
extern void test_import_vcf_prop_split_first_colon(void);
extern void test_import_vcf_prop_split_rejects(void);
extern void test_import_json_unescape_basic(void);
extern void test_import_json_unescape_unicode(void);
extern void test_import_json_unescape_safety(void);
extern void test_import_ics_datetime_full(void);
extern void test_import_ics_datetime_forms(void);
extern void test_import_ics_datetime_rejects(void);
extern void test_pim_doc_init_write(void);
extern void test_pim_doc_growth(void);
extern void test_pim_doc_overflow_cap(void);
extern void test_pim_doc_ical_escape(void);
extern void test_pim_doc_ical_prop(void);
extern void test_pim_copy_trunc_basic(void);
extern void test_pim_db_key_index_safe(void);
extern void test_pim_mint_uid_shape(void);
extern void test_pim_merge_should_replace(void);
extern void test_pim_carddav_scan_prefixed(void);
extern void test_pim_carddav_scan_entities(void);
extern void test_pim_carddav_split_and_uid(void);
extern void test_pim_carddav_join_and_safe(void);
extern void test_pim_vcf_build_payload_identity(void);
extern void test_pim_bump_replaces_mtime(void);
extern void test_pim_bump_width_change(void);
extern void test_pim_bump_appends_mtime(void);
extern void test_pim_bump_csv_untouched(void);
extern void test_pim_bump_plain_and_limits(void);
extern void test_forf_options_defaults(void);
extern void test_forf_parse_options(void);
extern void test_forf_parse_star(void);
extern void test_forf_parse_errors(void);
extern void test_forf_split_line(void);
extern void test_forf_command_set(void);
extern void test_arg_apply_modifiers(void);

extern void test_applib_alloc_free(void);
extern void test_applib_calloc_zeroes(void);
extern void test_applib_realloc(void);
extern void test_applib_strdup(void);
extern void test_applib_strndup(void);
extern void test_applib_free_null(void);
extern void test_applib_time_helpers(void);
extern void test_applib_uptime_formatted(void);
extern void test_applib_sysinfo(void);
extern void test_applib_printf(void);
extern void test_applib_wifi_ops(void);
extern void test_applib_input_timeout(void);
extern void test_applib_state(void);
extern void test_applib_menu_primitives(void);
extern void test_applib_read_password(void);
extern void test_applib_app_mode(void);
extern void test_applib_env_ops(void);
extern void test_applib_app_registry(void);

extern void test_db_name_valid_basic(void);
extern void test_db_name_valid_rejects_bad(void);
extern void test_db_name_valid_length(void);
extern void test_db_field_get_basic(void);
extern void test_db_field_get_edges(void);

extern void test_alarm_recur_weekday_matches(void);
extern void test_alarm_advance_daily(void);
extern void test_alarm_advance_none(void);
extern void test_alarm_advance_weekly_all_days(void);
extern void test_alarm_advance_weekly_single_day(void);
extern void test_alarm_parse_valid(void);
extern void test_alarm_parse_invalid(void);
extern void test_alarm_advance_monthly_by_day(void);
extern void test_alarm_advance_monthly_nth(void);
extern void test_alarm_advance_yearly(void);
extern void test_alarm_advance_event_dispatch(void);
extern void test_alarm_event_render_parse_roundtrip(void);
extern void test_alarm_event_render_omits_identity_when_unsynced(void);
extern void test_alarm_event_parse_tolerates_missing_keys(void);

extern void test_modal_timeout_basic(void);
extern void test_modal_timeout_case_and_zero(void);
extern void test_modal_timeout_rejects(void);
extern void test_modal_var_basic(void);
extern void test_modal_var_rejects(void);
extern void test_modal_focus_clamp(void);
extern void test_modal_focus_move_basic(void);
extern void test_modal_focus_move_bounds_and_page(void);
extern void test_modal_focus_move_grid(void);
extern void test_modal_progress_percent(void);
extern void test_modal_session_stack_push_pop(void);
extern void test_modal_session_stack_suspend_resume(void);
extern void test_modal_session_stack_switch_find(void);
extern void test_modal_session_stack_bounds_and_focus(void);
extern void test_view_parse_basic(void);
extern void test_view_parse_defaults(void);
extern void test_view_parse_missing(void);

extern void test_himem_parse_size_plain(void);
extern void test_himem_parse_size_suffix(void);
extern void test_himem_parse_size_hex(void);
extern void test_himem_parse_size_rejects(void);
extern void test_himem_parse_handle(void);
extern void test_strutil_crc32_vectors(void);
extern void test_himem_alloc_free_bounds(void);
extern void test_himem_quota_and_owner(void);
extern void test_himem_env_overlay_isolation(void);

extern void test_sync_name_ok(void);
extern void test_sync_mutex_take_release(void);
extern void test_sync_mutex_foreign(void);
extern void test_sync_event_once_and_timeout(void);
extern void test_svc_registry_guards(void);
extern void test_svc_bg_slot_helpers(void);

extern void test_hardware_wifi_tone(void);
extern void test_hardware_imu_orientation(void);
extern void test_hardware_charge_state(void);
extern void test_hardware_bmp_header(void);
extern void test_hardware_rgb565_to_bgr24(void);
extern void test_audio_output_parse(void);
extern void test_audio_output_name(void);
extern void test_audio_route_resolve(void);
extern void test_audio_amp_should_enable(void);
extern void test_audio_mic_stats(void);
extern void test_audio_mic_goertzel(void);
extern void test_audio_wav_params_ok(void);
extern void test_power_parse_default(void);
extern void test_power_parse_valid(void);
extern void test_power_parse_clamp_and_reject(void);
extern void test_power_wake_cause_strings(void);
extern void test_power_deep_wake_gpio_eligibility(void);
extern void test_power_pack_present_below_present_is_absent(void);
extern void test_power_pack_present_in_range_is_immediate(void);
extern void test_power_pack_present_rail_band_needs_stable_window(void);
extern void test_power_pack_present_rail_band_unstable_is_absent(void);
extern void test_power_pack_present_chg_stat_corroboration(void);
extern void test_battery_soc_at_full(void);
extern void test_battery_soc_at_empty(void);
extern void test_battery_soc_midrange(void);
extern void test_battery_soc_monotonic(void);
extern void test_battery_soc_known_points(void);

extern void test_serial_bmp_headers(void);
extern void test_serial_bmp_headers_small(void);
extern void test_screen_split_basic(void);
extern void test_screen_flow_select_errorlevel(void);
extern void test_screen_flow_select_value(void);
extern void test_screen_flow_select_order_and_bounds(void);
extern void test_gfind_hidden(void);
extern void test_gfind_store_dirs(void);
extern void test_gfind_ext_list(void);
extern void test_gfind_default_kinds(void);
extern void test_gfind_null_safe(void);
extern void test_screen_split_trims_and_drops_empties(void);
extern void test_screen_split_bounds(void);

extern void test_tui_default_color_roundtrip(void);
extern void test_tui_default_color_null_safe(void);
extern void test_tui_cursor_save_restore(void);
extern void test_tui_inactive_by_default(void);
extern void test_tui_rgb_to_dos_exact(void);
extern void test_tui_rgb_to_dos_nearest(void);
extern void test_tui_table_total_width(void);
extern void test_draw_hold_default_off(void);
extern void test_tui_table_parse_cursor(void);
extern void test_tui_table_parse_sel(void);
extern void test_tui_scroll_up_inactive_safe(void);
extern void test_tui_selftest_palette_clean(void);
extern void test_tui_selftest_coverage_clean(void);
extern void test_tui_selftest_metrics_clean(void);
extern void test_tui_selftest_check_clean(void);
extern void test_tui_bound_cell_inactive(void);
extern void test_tui_grid_resolve_portrait(void);
extern void test_tui_grid_resolve_landscape(void);
extern void test_tui_grid_resolve_tiny(void);
extern void test_ws_pane_add_close(void);
extern void test_ws_pane_duplicate_rejected(void);
extern void test_ws_pane_focus_cycle(void);
extern void test_ws_pane_hide_skips_focus(void);
extern void test_ws_pane_split(void);
extern void test_ws_pane_append_clear(void);
extern void test_ws_widget_add_remove(void);
extern void test_ws_widget_types(void);
extern void test_ws_hud_add_remove(void);
extern void test_ws_hud_refresh_cadence(void);
extern void test_ws_event_post_get_wait(void);
extern void test_ws_key_bind_unbind(void);
extern void test_ws_key_mode(void);
extern void test_ws_tap_add_hit(void);
extern void test_ws_workspace_reset(void);
extern void test_modal_init_reset(void);
extern void test_modal_mode_push_pop(void);
extern void test_modal_mode_switch(void);
extern void test_modal_bind_unbind(void);
extern void test_modal_chord_pending(void);
extern void test_modal_cmd_def_run(void);
extern void test_modal_scope_save_restore(void);
extern void test_modal_guard_set_get(void);
extern void test_modal_dialog_push_pop(void);
extern void test_modal_macro_record_replay(void);
extern void test_modal_repeat(void);

extern void test_clipboard_set_get(void);
extern void test_clipboard_empty_and_null(void);
extern void test_clipboard_file_flag(void);
extern void test_clipboard_copy_transcript(void);

extern void test_selection_range_normalize(void);
extern void test_selection_assembly_joins_rows(void);
extern void test_selection_assembly_trims_trailing_blanks(void);
extern void test_selection_assembly_keeps_inner_blanks(void);
extern void test_selection_copy_commits_once(void);
extern void test_selection_copy_empty_is_not_committed(void);
extern void test_selection_text_span_crosses_lines(void);
extern void test_selection_text_span_trims_line_blanks(void);
extern void test_selection_text_span_rejects_empty(void);
extern void test_selection_text_span_from_range(void);
extern void test_selection_row_col_roundtrip(void);
extern void test_selection_utf8_indices(void);

extern void test_history_file_roundtrip(void);
extern void test_history_file_skips_blanks(void);
extern void test_history_file_null_stream(void);

extern void test_completion_empty_line(void);
extern void test_completion_first_token_includes_help_names(void);
extern void test_completion_match_index_bounds(void);
extern void test_ghost_first_token_prefix(void);
extern void test_ghost_usage_flag(void);

extern void test_history_search_matches_basic(void);
extern void test_history_search_matches_null(void);
extern void test_history_generation_advances(void);
extern void test_markdown_plain_passthrough(void);
extern void test_markdown_emphasis(void);
extern void test_markdown_links(void);
extern void test_markdown_blocks(void);
extern void test_markdown_doc_tables(void);
extern void test_markdown_doc_fences(void);
extern void test_markdown_display_width(void);
extern void test_markdown_render_html(void);
extern void test_markdown_render_html_page(void);
extern void test_markdown_html_lists(void);
extern void test_markdown_html_table(void);
extern void test_markdown_html_inline(void);
extern void test_markdown_html_links_images(void);
extern void test_markdown_html_heading_fence(void);
extern void test_markdown_html_measure(void);
extern void test_markdown_print_widths(void);
extern void test_markdown_render_print(void);
extern void test_markdown_strip_ansi(void);
extern void test_markdown_auto_toggle(void);
extern void test_markdown_expand_form_feeds(void);
extern void test_html_render_basic(void);
extern void test_html_render_entities(void);
extern void test_html_render_lists(void);
extern void test_html_render_nested_list(void);
extern void test_html_render_table(void);
extern void test_html_render_links_images(void);
extern void test_html_render_skips_head_script_style(void);
extern void test_html_render_pre_preserves(void);
extern void test_html_render_comment_and_doctype(void);
extern void test_html_render_blockquote(void);
extern void test_html_render_measure_and_truncate(void);
extern void test_html_render_malformed_is_tolerated(void);
extern void test_dom_canvas_attributes(void);
extern void test_html_canvas_fallback_ansi(void);
extern void test_dom_raw_text_script_style(void);
extern void test_html_long_attribute_does_not_leak(void);
extern void test_css_comments_are_skipped(void);
extern void test_dom_html5_form_controls(void);
extern void test_dom_html5_semantic_and_grid(void);
extern void test_dom_css_layout_properties(void);
extern void test_css_visual_subset(void);
extern void test_css_extended_selectors(void);
extern void test_dom_event_dispatch_hook(void);
extern void test_html_reader_form_controls(void);
extern void test_dom_render_canvas_fallback(void);
extern void test_dom_render_canvas_bitmap(void);
extern void test_dom_css_background_properties(void);
extern void test_dom_render_fill_bg_callback(void);
extern void test_dom_background_alpha(void);
extern void test_dom_transparent_skips_fill(void);
extern void test_dom_opacity_multiplies_fill(void);
extern void test_dom_render_text_alpha_composited(void);
extern void test_dom_render_main_focus(void);
extern void test_dom_render_depth_cap_keeps_text(void);
extern void test_filetype_batch(void);
extern void test_filetype_markdown(void);
extern void test_filetype_json_text(void);
extern void test_filetype_unknown(void);
extern void test_filetype_image(void);
extern void test_filetype_html(void);
extern void test_filetype_has_extension(void);
extern void test_json_validate_ok(void);
extern void test_json_validate_bad(void);
extern void test_json_pretty(void);
extern void test_gfx_rgb_to_565(void);
extern void test_gfx_alloc_bounds(void);
extern void test_gfx_pixel_clip(void);
extern void test_gfx_line_endpoints(void);
extern void test_gfx_rect_fill_and_border(void);
extern void test_gfx_circle_outline_and_fill(void);
extern void test_gfx_bmp_parse_ok(void);
extern void test_gfx_bmp_parse_rejects(void);
extern void test_gfx_bmp_decode_565(void);
extern void test_gfx_bmp_ex_32bit_top_down(void);
extern void test_gfx_bmp_ex_large_and_scaled(void);
extern void test_gfx_bmp_fit(void);
extern void test_gfx_blit_scaled(void);
extern void test_gfx_rotate_cw(void);
extern void test_gfx_blit_clip_transparent(void);
extern void test_gfx_565_to_888_row(void);
extern void test_gfx_hline_vline_clip(void);
extern void test_gfx_triangle_fill_outline(void);
extern void test_gfx_polygon_fill_outline(void);
extern void test_gfx_ellipse(void);
extern void test_gfx_flood_fill(void);
extern void test_gfx_font_table(void);
extern void test_gfx_font_extended(void);
extern void test_gfx_text_render(void);
extern void test_gfx_view_map(void);
extern void test_gfx_view_clip_line(void);
extern void test_gfx_view_line_draws(void);
extern void test_gfx_view_nice_step(void);
extern void test_gfx_frame_stats_intervals(void);
extern void test_gfx_frame_stats_dropped(void);
extern void test_gfx_blend_565(void);
extern void test_gfx_line_aa(void);
extern void test_gfx_circle_aa(void);
extern void test_gfx_rect_aa(void);
extern void test_gfx_gradient(void);
extern void test_gfx_blit_atlas(void);
extern void test_gfx_composite(void);
extern void test_gfx_dither_to_dos(void);
extern void test_gfx_surface_to_dos_cells(void);
extern void test_gfx_blend_565_q10(void);
extern void test_gfx_surface_composite_q10(void);
extern void test_gfx_surface_gradient_stops(void);
extern void test_gfx_surface_sample_bilinear(void);
extern void test_gfx_surface_blit_scaled_smooth(void);
extern void test_gfx_vga_capability(void);
extern void test_asset_crc32_vectors(void);
extern void test_csv_split_simple(void);
extern void test_csv_split_quoted(void);
extern void test_csv_split_empty(void);
extern void test_csv_split_over_max(void);
extern void test_csv_split_exhaustion(void);
extern void test_csv_substitute_refs(void);
extern void test_csv_substitute_ranges(void);
extern void test_csv_format_field(void);
extern void test_csv_split_quoted_newline(void);
extern void test_csv_next_record_multiline(void);
extern void test_csv_quote_field_shared(void);
extern void test_shell_key_fifo_empty(void);
extern void test_shell_key_fifo_order(void);
extern void test_shell_key_fifo_modifiers(void);
extern void test_shell_key_fifo_wrap(void);
extern void test_shell_key_fifo_full(void);
extern void test_shell_key_fifo_reset(void);
extern void test_shell_key_fifo_null(void);
extern void test_bind_set_and_lookup(void);
extern void test_bind_rejects_non_fkey(void);
extern void test_bind_get_by_index(void);
extern void test_bind_chord_set_and_lookup(void);
extern void test_bind_chord_rejects(void);
extern void test_macro_idle_paths(void);
extern void test_macro_record_and_exclude(void);
extern void test_macro_record_overflow(void);
extern void test_macro_double_record(void);
extern void test_trap_install_and_clear(void);
extern void test_trap_raise_publishes_ordinary_variables(void);
extern void test_trap_fire_is_one_shot(void);
extern void test_trap_ignores_success(void);
extern void test_native_payload_header_parse(void);
extern void test_native_payload_bounds_rejection(void);
extern void test_native_payload_arch_abi_mismatch(void);
extern void test_native_payload_truncated_payload(void);
extern void test_native_payload_no_verifier_degradation(void);
extern void test_native_payload_crc_rejection(void);
extern void test_native_payload_reserved_and_api_set(void);
extern void test_native_payload_verifier_queries(void);
extern void test_native_payload_full_verify_with_hooks(void);
extern void test_native_payload_hash_and_signature_rejection(void);
extern void test_native_exec_export_table_parse(void);
extern void test_native_exec_export_table_rejects(void);
extern void test_native_exec_api_bits(void);
extern void test_native_exec_plan_header_and_abi_verdicts(void);
extern void test_native_exec_inspect_full_verify(void);
extern void test_tui_frame_diff_and_commit(void);
extern void test_tui_frame_dirty_rect_helpers(void);
extern void test_tui_frame_render_markup(void);
extern void test_tui_frame_render_runs(void);
extern void test_tui_frame_color_palette(void);
extern void test_tui_layout_rects(void);
extern void test_tui_scroll_clamp_and_focus_wrap(void);
extern void test_tui_widget_focus_and_scroll_regions(void);
extern void test_tui_widgets_route_uses_modal_and_events(void);
extern void test_crypt_derive_deterministic(void);
extern void test_crypt_mem_roundtrip(void);
extern void test_crypt_mem_rejects(void);
extern void test_p4crypto_random_and_zero(void);
extern void test_p4crypto_ct_equal(void);
extern void test_p4crypto_gcm_wrap_roundtrip(void);
extern void test_vault_generate_password_shape(void);
extern void test_vault_generate_password_clamps(void);
extern void test_vault_locked_guards(void);
extern void test_vault_argument_validation(void);
extern void test_hid_ascii_letters(void);
extern void test_hid_ascii_digits(void);
extern void test_hid_ascii_shifted_symbols(void);
extern void test_hid_ascii_unsupported(void);
extern void test_hid_registry(void);
extern void test_sw_aes256_block_kat(void);
extern void test_sw_gcm_empty_vector(void);
extern void test_sw_gcm_16zero_vector(void);
extern void test_sw_gcm_ref3_vector(void);
extern void test_sw_gcm_hw_crosscheck(void);
extern void test_sw_gcm_64zero_vector(void);
extern void test_tcp_parse_target_ok(void);
extern void test_tcp_parse_target_rejects(void);
extern void test_tcp_unescape(void);
extern void test_tcp_sanitize(void);
extern void test_netsvc_remaining_roundtrip(void);
extern void test_netsvc_connect_codec(void);
extern void test_netsvc_publish_codec(void);
extern void test_netsvc_subscribe_codec(void);
extern void test_netsvc_topic_matches(void);
extern void test_netsvc_backoff(void);
extern void test_netsvc_outbox_codec(void);
extern void test_userial_parse_id_ok(void);
extern void test_userial_parse_id_rejects(void);
extern void test_userial_parse_coding_defaults(void);
extern void test_userial_parse_coding_values(void);
extern void test_userial_parse_coding_rejects(void);
extern void test_asset_parse_ok(void);
extern void test_asset_parse_skip(void);
extern void test_asset_parse_bad(void);
extern void test_pkg_app_name_from_appinfo_ok(void);
extern void test_pkg_app_name_from_appinfo_bad(void);
extern void test_rss_store_name_ok(void);
extern void test_rss_store_record_roundtrip(void);
extern void test_rss_store_record_no_auth(void);
extern void test_rss_store_record_rejects(void);
extern void test_rss_store_render_rejects_separator(void);
extern void test_rss_store_read_line(void);
extern void test_rss_store_directives(void);
extern void test_rss_opml_parse_standard(void);
extern void test_rss_opml_parse_extensions(void);
extern void test_rss_opml_parse_sanitizes_names(void);
extern void test_rss_opml_parse_limits_and_duplicates(void);
extern void test_rss_opml_parse_rejects(void);
extern void test_rss_opml_parse_bounds(void);
extern void test_rss_opml_write_null_safe(void);
extern void test_browser_image_cache_roundtrip(void);
extern void test_browser_image_cache_miss_and_null(void);
extern void test_browser_image_cache_refresh_in_place(void);
extern void test_browser_image_cache_lru_eviction(void);
extern void test_browser_image_cache_clear(void);
extern void test_browser_page_cache_degrades_without_a_page(void);
extern void test_tui_page_shot_bounds(void);
extern void test_pkg_sign_line(void);
extern void test_pkg_sign_canonical(void);
extern void test_pkg_sign_hash(void);
extern void test_pkg_sign_verify(void);
extern void test_pkg_sign_check_manifest(void);
extern void test_pkg_sign_stock_manifest(void);
extern void test_pkg_version_compare(void);
extern void test_pkg_requires_parse(void);
extern void test_pkg_sanitize_pipe_field(void);
extern void test_pkg_services_parse(void);
extern void test_store_path_parse(void);
extern void test_imgdec_probe_all(void);
extern void test_imgdec_probe_rejects_out_of_range(void);
extern void test_imgdec_rgb565_conversion(void);
extern void test_imgdec_probe_bmp_dims(void);
extern void test_usb_hid_layout_real_mouse(void);
extern void test_usb_hid_layout_extract_report(void);
extern void test_usb_hid_layout_extract_axis_extremes(void);
extern void test_usb_hid_layout_without_wheel(void);
extern void test_usb_hid_layout_report_id(void);
extern void test_usb_hid_layout_rejects_bad_descriptor(void);
extern void test_usb_consumer_array_layout(void);
extern void test_usb_consumer_variable_layout(void);
extern void test_usb_consumer_rejects_bad_descriptor(void);
extern void test_jsengine_allocator_usable_size_matches_request(void);
extern void test_js_canvas_fill_rect_and_clear(void);
extern void test_js_canvas_global_alpha(void);
extern void test_js_canvas_transform_translate_scale(void);
extern void test_js_canvas_stroke_rect_border(void);
extern void test_js_canvas_path_fill_and_arc(void);
extern void test_js_canvas_text_and_measure(void);
extern void test_js_canvas_resize_resets_bitmap(void);
extern void test_js_canvas_snapshot_downsample(void);
extern void test_js_canvas_parse_color(void);
extern void test_js_canvas_linear_gradient_rect(void);
extern void test_js_canvas_rounded_rect_shadow(void);
extern void test_css_color_hex_forms(void);
extern void test_css_color_rgb_and_alpha(void);
extern void test_css_color_transparent_and_named(void);
extern void test_css_color_dos_quantisation(void);
extern void test_css_color_blend(void);
extern void test_css_color_is_the_canvas_parser(void);
extern void test_emoji_detects_ranges(void);
extern void test_emoji_detects_modifiers(void);
extern void test_emoji_fallback_map(void);
extern void test_emoji_utf8_round_trip(void);
extern void test_emoji_fallback_is_valid_utf8(void);
extern void test_emoji_glyphs_are_in_font(void);
extern void test_theme_registry(void);
extern void test_theme_lookup(void);
extern void test_theme_set_and_active(void);
extern void test_header_layout_all_full(void);
extern void test_header_layout_compacts_sides(void);
extern void test_header_layout_center_yields_first(void);
extern void test_header_layout_requests_smaller_font(void);
extern void test_header_layout_degenerate(void);
extern void test_header_status_glyphs(void);
extern void test_header_status_wifi(void);
extern void test_header_status_bt_usb(void);
extern void test_header_status_sd(void);
extern void test_header_status_system_tone(void);
extern void test_header_notify_queue_fifo(void);
extern void test_header_notify_queue_overflow_drops_oldest(void);
extern void test_header_notify_queue_clear_and_blank(void);
extern void test_header_refresh_priority(void);
extern void test_header_refresh_clock_and_idle_off(void);
extern void test_clock_format_hm_snapshot(void);
extern void test_clock_timer_start_stop(void);
extern void test_clock_timer_lap_and_status(void);
extern void test_clock_timer_usage_and_restart(void);
extern void test_clock_rtc_restore_math(void);
extern void test_clock_rtc_bcd(void);

/* Browser render + locale + error-string table */
extern void test_browser_render_heading_and_paragraph(void);
extern void test_browser_render_link_is_colored(void);
extern void test_browser_render_image_alt_text(void);
extern void test_browser_render_list_items(void);
extern void test_browser_render_null_and_empty_are_safe(void);
extern void test_browser_render_reinit_does_not_leak(void);
extern void test_locale_date_orders(void);
extern void test_locale_time_24h_and_12h(void);
extern void test_locale_number_thousands_separator(void);
extern void test_locale_get_set_name_and_bounds(void);
extern void test_locale_parse_names_and_codes(void);
extern void test_cookie_store_and_scope(void);
extern void test_cookie_delete_and_clear(void);
extern void test_cookie_rejects_malformed_headers(void);
extern void test_cookie_expiry_is_honoured(void);
extern void test_cookie_capacity_eviction(void);
extern void test_error_code_string_known(void);
extern void test_error_code_string_unknown(void);
extern void test_error_code_string_never_null(void);
extern void test_archive_crc32_reference(void);
extern void test_archive_crc32_incremental(void);
extern void test_archive_octal_roundtrip(void);
extern void test_archive_unoctal_rejects(void);
extern void test_archive_header_roundtrip(void);
extern void test_archive_header_dir_and_split(void);
extern void test_archive_header_rejects(void);
extern void test_archive_entry_fits(void);
extern void test_archive_path_safe(void);
extern void test_video_fps_parse_and_interval(void);
extern void test_video_options_parse_flags(void);
extern void test_video_frame_order_and_dedup(void);
extern void test_video_manifest_and_cursor(void);
extern void test_video_epub_toc_spine_edges(void);
extern void test_video_archive_machine_row_bounds(void);
extern void test_engine3d_math_basics(void);
extern void test_engine3d_inverse_affine(void);
extern void test_engine3d_init_and_shade_ramp(void);
extern void test_engine3d_mesh_bounds(void);
extern void test_engine3d_backface_cull(void);
extern void test_engine3d_depth_order(void);
extern void test_engine3d_wire_and_clip(void);

/* CAS / CHAT / EPUB suites. These were written in Unity's self-registering
 * TEST_CASE form, but nothing pulled those objects out of libmain.a, so the
 * constructor never ran and the tests silently never executed. They are now
 * explicit functions + RUN_TEST entries like every other suite. */
/* CAS suite (converted from TEST_CASE self-registration). */
extern void test_cas_01(void);
extern void test_cas_02(void);
extern void test_cas_03(void);
extern void test_cas_04(void);
extern void test_cas_05(void);
extern void test_cas_06(void);
extern void test_cas_07(void);
extern void test_cas_08(void);
extern void test_cas_09(void);
extern void test_cas_10(void);
extern void test_cas_11(void);
extern void test_cas_12(void);
extern void test_cas_13(void);
extern void test_cas_14(void);
extern void test_cas_15(void);
extern void test_cas_16(void);
extern void test_cas_17(void);
extern void test_cas_18(void);
extern void test_cas_19(void);
extern void test_cas_20(void);
extern void test_cas_21(void);
extern void test_cas_22(void);
extern void test_cas_23(void);
extern void test_cas_24(void);
extern void test_cas_25(void);
extern void test_cas_26(void);
extern void test_cas_27(void);
extern void test_cas_28(void);
extern void test_cas_29(void);
extern void test_cas_30(void);
extern void test_cas_31(void);
extern void test_cas_32(void);
extern void test_cas_33(void);
extern void test_cas_34(void);
extern void test_cas_35(void);
extern void test_cas_36(void);
extern void test_cas_37(void);
extern void test_cas_38(void);
extern void test_cas_39(void);
extern void test_cas_40(void);

/* CHAT suite (converted from TEST_CASE self-registration). */
extern void test_chat_01(void);
extern void test_chat_02(void);
extern void test_chat_03(void);
extern void test_chat_04(void);

/* EPUB suite (converted from TEST_CASE self-registration). */
extern void test_epub_01(void);
extern void test_epub_02(void);
extern void test_epub_03(void);
extern void test_epub_04(void);
extern void test_epub_05(void);
extern void test_epub_06(void);
extern void test_epub_07(void);
extern void test_epub_08(void);

void app_main(void)
{
    printf("\n=== P4MiniShell Unit Tests ===\n\n");

    /* The prompt renderer and the keypress queue are shell-core state, so
     * the module has to be initialized before those suites run. Transcript
     * writes are safe without LVGL: they land in the RAM buffer and the
     * widget pointer is NULL. */
    shell_init();

    /* The expression evaluator reads the batch module's environment table,
     * so that module must be initialized before those suites run. */
    batch_init();

    /* Shell parser tests */
    UNITY_BEGIN();
    RUN_TEST(test_shell_parser_split_args);
    RUN_TEST(test_shell_parser_trim);
    RUN_TEST(test_shell_parser_count_args);
    RUN_TEST(test_shell_parser_text_equals);
    RUN_TEST(test_shell_parser_percentage_parse);
    RUN_TEST(test_shell_abort_initially_clear);
    RUN_TEST(test_shell_abort_request_and_clear);
    RUN_TEST(test_shell_command_busy_tracks);
    RUN_TEST(test_redirect_capture_nested);
    RUN_TEST(test_shell_parser_echo_glued);
    UNITY_END();

    /* On-device breadcrumb trail (pure formatter) */
    UNITY_BEGIN();
    RUN_TEST(test_breadcrumb_format_full);
    RUN_TEST(test_breadcrumb_format_empty);
    RUN_TEST(test_breadcrumb_format_truncates);
    RUN_TEST(test_breadcrumb_format_null_out);
    UNITY_END();

    /* `os` facade pure parse/format contract (same core as the host gate) */
    UNITY_BEGIN();
    RUN_TEST(test_os_parse_area_and_bare);
    RUN_TEST(test_os_parse_case_insensitive);
    RUN_TEST(test_os_parse_ver_no_mode);
    RUN_TEST(test_os_parse_pwr_status);
    RUN_TEST(test_os_pwr_rejects_list_and_free);
    RUN_TEST(test_os_parse_rejects_unknown_area);
    RUN_TEST(test_os_parse_rejects_bad_mode);
    RUN_TEST(test_os_parse_rejects_duplicate_mode);
    RUN_TEST(test_os_parse_rejects_missing_argv);
    RUN_TEST(test_os_mode_allows_matrix);
    RUN_TEST(test_os_area_names);
    RUN_TEST(test_os_status_names);
    RUN_TEST(test_os_format_field_basic);
    RUN_TEST(test_os_format_field_unavailable);
    RUN_TEST(test_os_format_field_null_value);
    RUN_TEST(test_os_format_field_sanitizes);
    RUN_TEST(test_os_format_field_truncation_is_explicit);
    RUN_TEST(test_os_format_field_bad_args);
    RUN_TEST(test_os_format_status_ok);
    RUN_TEST(test_os_format_status_unavailable);
    RUN_TEST(test_os_format_status_invalid_area);
    UNITY_END();

    /* MCP JSON-RPC request builder + client defaults */
    UNITY_BEGIN();
    RUN_TEST(test_mcp_build_request_basic);
    RUN_TEST(test_mcp_build_request_no_params);
    RUN_TEST(test_mcp_build_request_truncates);
    RUN_TEST(test_mcp_build_request_rejects_empty);
    RUN_TEST(test_mcp_init_defaults);
    UNITY_END();

    /* Shell history tests */
    UNITY_BEGIN();
    RUN_TEST(test_shell_history_store);
    RUN_TEST(test_shell_history_recall);
    RUN_TEST(test_shell_history_password_mask);
    RUN_TEST(test_shell_format_command_masks_password);
    RUN_TEST(test_shell_format_command_passthrough);
    RUN_TEST(test_shell_format_command_handles_null);
    UNITY_END();

    /* Prompt template and keypress-wait tests */
    UNITY_BEGIN();
    RUN_TEST(test_shell_prompt_template_roundtrip);
    RUN_TEST(test_shell_prompt_metacharacters);
    RUN_TEST(test_shell_prompt_path_expansion);
    RUN_TEST(test_shell_title_roundtrip);
    RUN_TEST(test_shell_title_truncates);
    RUN_TEST(test_shell_key_wait_state);
    UNITY_END();

    /* Quoting, escaping, and command chaining tests */
    UNITY_BEGIN();
    RUN_TEST(test_shell_quoting_find_unquoted);
    RUN_TEST(test_shell_quoting_unescape);
    RUN_TEST(test_shell_quoting_split_args);
    RUN_TEST(test_shell_chain_split);
    RUN_TEST(test_shell_chain_parens);
    RUN_TEST(test_shell_chain_while_guard);
    RUN_TEST(test_shell_group_match);
    RUN_TEST(test_shell_group_depth);
    UNITY_END();

    /* Pipeline detection, redirection awareness, and chain edge cases */
    UNITY_BEGIN();
    RUN_TEST(test_pipe_detection_agreement);
    RUN_TEST(test_redirection_quote_awareness);
    RUN_TEST(test_chain_pipe_vs_chain_under_quotes);
    RUN_TEST(test_chain_single_quote_protection);
    RUN_TEST(test_chain_truncation_with_pipes);
    RUN_TEST(test_chain_empty_and_whitespace);
    RUN_TEST(test_find_unquoted_pipe);
    RUN_TEST(test_redirect_target_kind);
    RUN_TEST(test_redirect_parse_missing_target);
    RUN_TEST(test_redirect_parse_handle_prefix);
    RUN_TEST(test_guard_command_detection);
    UNITY_END();

    /* Storage formatting and matching tests */
    UNITY_BEGIN();
    RUN_TEST(test_storage_format_size);
    RUN_TEST(test_storage_wildcard_match);
    RUN_TEST(test_storage_paths_are_same);
    RUN_TEST(test_storage_path_helpers);
    UNITY_END();

    /* DOS-parity pure helpers: hexdump rows, DEBUG parsing, volumes, MBR */
    UNITY_BEGIN();
    RUN_TEST(test_hex_row_full);
    RUN_TEST(test_hex_row_short);
    RUN_TEST(test_hex_row_rejects);
    RUN_TEST(test_debug_parse_hex_addr);
    RUN_TEST(test_debug_parse_hex_byte);
    RUN_TEST(test_debug_addr_guards);
    RUN_TEST(test_volume_of_vfs_path);
    RUN_TEST(test_mbr_decode_rejects);
    RUN_TEST(test_mbr_decode_entries);
    UNITY_END();

    /* CERTS DER helpers */
    UNITY_BEGIN();
    RUN_TEST(test_certs_der_to_pem_roundtrip);
    RUN_TEST(test_certs_der_to_pem_rejects);
    UNITY_END();

    /* Portal HTML helpers */
    UNITY_BEGIN();
    RUN_TEST(test_portal_html_escape_plain);
    RUN_TEST(test_portal_html_escape_entities);
    RUN_TEST(test_portal_html_escape_truncates);
    UNITY_END();

    /* findstr regex / literal matcher tests */
    UNITY_BEGIN();
    RUN_TEST(test_findstr_regex_literal);
    RUN_TEST(test_findstr_regex_case);
    RUN_TEST(test_findstr_regex_anchors);
    RUN_TEST(test_findstr_regex_dot_and_star);
    RUN_TEST(test_findstr_regex_class);
    RUN_TEST(test_findstr_regex_escapes);
    RUN_TEST(test_findstr_match_literal);
    RUN_TEST(test_findstr_match_switches);
    RUN_TEST(test_findstr_match_regex);
    UNITY_END();

    /* comp byte-comparison helper tests */
    UNITY_BEGIN();
    RUN_TEST(test_comp_identical);
    RUN_TEST(test_comp_byte_difference);
    RUN_TEST(test_comp_length_difference);
    RUN_TEST(test_comp_case);
    RUN_TEST(test_comp_mid_buffer_difference);
    UNITY_END();

    /* ps/top /O: row comparator tests */
    UNITY_BEGIN();
    RUN_TEST(test_task_sort_by_name);
    RUN_TEST(test_task_sort_by_cpu);
    RUN_TEST(test_task_sort_by_stack);
    RUN_TEST(test_task_sort_by_priority);
    RUN_TEST(test_task_sort_by_state);
    RUN_TEST(test_task_sort_name_tie_break);
    RUN_TEST(test_task_sort_null_safe);
    UNITY_END();

    /* Task manager core (pool config + nice parsing) tests */
    UNITY_BEGIN();
    RUN_TEST(test_tmgr_pool_config);
    RUN_TEST(test_tmgr_priority_bounds);
    RUN_TEST(test_tmgr_event_names);
    RUN_TEST(test_tmgr_clamp_priority);
    RUN_TEST(test_tmgr_parse_absolute);
    RUN_TEST(test_tmgr_parse_relative);
    RUN_TEST(test_tmgr_parse_rejects);
    UNITY_END();

    /* DOS file-association argument helpers */
    UNITY_BEGIN();
    RUN_TEST(test_assoc_normalize_ext);
    RUN_TEST(test_assoc_normalize_ext_bounds);
    RUN_TEST(test_assoc_split_arg);
    UNITY_END();

    /* Batch arithmetic expression tests */
    UNITY_BEGIN();
    RUN_TEST(test_batch_expr_literals);
    RUN_TEST(test_batch_expr_arithmetic);
    RUN_TEST(test_batch_expr_bitwise);
    RUN_TEST(test_batch_expr_variables);
    RUN_TEST(test_batch_expr_bracket_names);
    RUN_TEST(test_batch_expr_comparisons);
    RUN_TEST(test_batch_expr_logical);
    RUN_TEST(test_batch_expr_errors);
    RUN_TEST(test_batch_label_is_line);
    RUN_TEST(test_batch_label_extract);
    RUN_TEST(test_batch_on_parse);
    RUN_TEST(test_batch_on_select);
    RUN_TEST(test_batch_on_dispatch_selection);
    RUN_TEST(test_batch_forl_parse);
    RUN_TEST(test_batch_while_keywords);
    RUN_TEST(test_batch_fora_collect);
    RUN_TEST(test_batch_switch_select);
    RUN_TEST(test_batch_shift_parse_start);
    RUN_TEST(test_batch_forf_option_defaults);
    RUN_TEST(test_batch_str_split_and_bounded_random);
    UNITY_END();

    /* Variable expansion tests */
    UNITY_BEGIN();
    RUN_TEST(test_variable_expansion_env_var);
    RUN_TEST(test_variable_expansion_empty_name);
    RUN_TEST(test_variable_expansion_single_quotes);
    RUN_TEST(test_variable_expansion_caret_escape);
    RUN_TEST(test_variable_expansion_multiple);
    RUN_TEST(test_variable_expansion_errorlevel);
    RUN_TEST(test_variable_expansion_pseudo_vars);
    RUN_TEST(test_variable_expansion_output_truncated);
    RUN_TEST(test_variable_expansion_null_input);
    RUN_TEST(test_variable_expansion_null_output);
    RUN_TEST(test_variable_expansion_no_batch_frame);
    RUN_TEST(test_variable_expansion_tilde_modifiers);
    RUN_TEST(test_variable_expansion_substring);
    RUN_TEST(test_variable_expansion_replace);
    RUN_TEST(test_variable_expansion_for_loop_var);
    RUN_TEST(test_variable_expansion_array_names);
    RUN_TEST(test_variable_expansion_delayed);
    RUN_TEST(test_variable_expansion_delayed_scope);
    RUN_TEST(test_variable_expansion_err_level_vars);
    RUN_TEST(test_variable_expansion_system_slots);
    RUN_TEST(test_variable_numeric_names_rejected);
    RUN_TEST(test_variable_virtual_names_not_stored);
    UNITY_END();

    /* Debug log tests */
    UNITY_BEGIN();
    RUN_TEST(test_debug_log_push_and_read);
    RUN_TEST(test_debug_log_warning_count);
    RUN_TEST(test_debug_log_error_does_not_increment_warning);
    RUN_TEST(test_debug_log_info_does_not_increment_warning);
    RUN_TEST(test_debug_log_ring_overflow);
    RUN_TEST(test_debug_log_push_null);
    RUN_TEST(test_debug_get_entry_order_and_range);
    UNITY_END();

    /* Debug event ring + formatter tests */
    UNITY_BEGIN();
    RUN_TEST(test_debug_event_push_and_get);
    RUN_TEST(test_debug_ring_overflow);
    RUN_TEST(test_debug_reset_clears_sequence);
    RUN_TEST(test_debug_format_bare_and_txt);
    RUN_TEST(test_debug_format_csv_escapes);
    RUN_TEST(test_debug_format_json);
    RUN_TEST(test_debug_format_null_safety);
    RUN_TEST(test_debug_severity_labels);
    RUN_TEST(test_debug_trace_switch);
    RUN_TEST(test_debug_hex_parsers);
    UNITY_END();

    /* Wi-Fi state machine tests */
    UNITY_BEGIN();
    RUN_TEST(test_wifi_state_transitions);
    RUN_TEST(test_wifi_mutex);
    UNITY_END();

    /* ANSI format tests */
    UNITY_BEGIN();
    RUN_TEST(test_ansi_format_basic);
    RUN_TEST(test_ansi_format_colors);
    RUN_TEST(test_ansi_strip_to_plain);
    RUN_TEST(test_ansi_format_width_flags);
    RUN_TEST(test_ansi_to_lvgl_recolor);
    RUN_TEST(test_ansi_image_ramp);
    RUN_TEST(test_ansi_csi_trailing_complete);
    RUN_TEST(test_ansi_csi_trailing_split);
    RUN_TEST(test_ansi_osc8_strip);
    UNITY_END();

    /* CONFIG.SYS directive line-editing tests */
    UNITY_BEGIN();
    RUN_TEST(test_config_get_simple);
    RUN_TEST(test_config_get_case_and_spacing);
    RUN_TEST(test_config_get_comments_and_absent);
    RUN_TEST(test_config_get_prefix_does_not_match);
    RUN_TEST(test_config_upsert_replaces_existing);
    RUN_TEST(test_config_upsert_appends_when_absent);
    RUN_TEST(test_config_upsert_dedupes_multiple_lines);
    RUN_TEST(test_config_upsert_into_empty);
    RUN_TEST(test_config_upsert_overflow_refused);
    RUN_TEST(test_config_remove_existing);
    RUN_TEST(test_config_remove_absent);
    RUN_TEST(test_config_remove_multiple);
    RUN_TEST(test_config_remove_last_line_no_newline);
    UNITY_END();

    /* Editor document-model tests */
    UNITY_BEGIN();
    RUN_TEST(test_editor_osk_key_from_label);
    RUN_TEST(test_editor_key_from_usb_spell);
    RUN_TEST(test_editor_spell_tokenizer);
    RUN_TEST(test_editor_spell_user_validation);
    RUN_TEST(test_editor_spell_ignore_session);
    RUN_TEST(test_editor_spell_user_list_empty);
    RUN_TEST(test_editor_cursor_word);
    RUN_TEST(test_editor_link_under_cursor);
    RUN_TEST(test_editor_word_count);
    RUN_TEST(test_editor_new_doc);
    RUN_TEST(test_editor_insert_and_cursor);
    RUN_TEST(test_editor_newline_split_and_join);
    RUN_TEST(test_editor_delete_forward);
    RUN_TEST(test_editor_overwrite_toggle);
    RUN_TEST(test_editor_delete_line_and_eol);
    RUN_TEST(test_editor_doc_home_end);
    RUN_TEST(test_editor_find_next);
    RUN_TEST(test_editor_replace_next);
    RUN_TEST(test_editor_undo_redo);
    RUN_TEST(test_editor_selection);
    RUN_TEST(test_editor_selection_copy_lf);
    RUN_TEST(test_editor_selection_copy_crlf);
    RUN_TEST(test_editor_set_path);
    RUN_TEST(test_editor_paste_multiline);
    RUN_TEST(test_editor_lex_batch);
    RUN_TEST(test_editor_lex_json);
    RUN_TEST(test_editor_replace_all);
    RUN_TEST(test_editor_comment_toggle);
    RUN_TEST(test_editor_match_jump);
    RUN_TEST(test_editor_undo_restores_clean);
    RUN_TEST(test_editor_newline_auto_indent);
    RUN_TEST(test_editor_lex_markdown);
    RUN_TEST(test_editor_lex_html);
    RUN_TEST(test_editor_html_comment_toggle);
    RUN_TEST(test_editor_newline_on_empty_doc);
    RUN_TEST(test_editor_selection_delete_empty_start);
    RUN_TEST(test_editor_word_nav_empty_line);
    RUN_TEST(test_editor_line_cap_bounded);
    RUN_TEST(test_editor_undo_redo_empty_last_line);
    RUN_TEST(test_editor_find_wrap_boundary);
    RUN_TEST(test_editor_undo_ring_wrap_free);
    RUN_TEST(test_editor_selection_delete_multirow_tail);
    RUN_TEST(test_editor_format_line_number);
    RUN_TEST(test_editor_csv_renders_as_plain_lines);
    RUN_TEST(test_editor_csv_extension_is_plain);
    UNITY_END();

    /* On-screen keyboard input deduplication tests */
    UNITY_BEGIN();
    RUN_TEST(test_keyboard_mode_names);
    RUN_TEST(test_keyboard_mode_parse);
    RUN_TEST(test_keyboard_capability_mapping);
    RUN_TEST(test_keyboard_osk_dedup);
    UNITY_END();

    /* `calc` float evaluator tests */
    UNITY_BEGIN();
    RUN_TEST(test_calc_arithmetic);
    RUN_TEST(test_calc_power_and_mod);
    RUN_TEST(test_calc_hex_literals);
    RUN_TEST(test_calc_math_functions);
    RUN_TEST(test_calc_trig_degrees);
    RUN_TEST(test_calc_trig_radians);
    RUN_TEST(test_calc_math_errors);
    RUN_TEST(test_calc_new_math_functions);
    RUN_TEST(test_calc_new_math_errors);
    RUN_TEST(test_calc_string_functions);
    RUN_TEST(test_calc_string_numbers);
    RUN_TEST(test_calc_string_errors);
    RUN_TEST(test_calc_instr);
    RUN_TEST(test_calc_base_and_units);
    RUN_TEST(test_calc_env_variables);
    RUN_TEST(test_calc_command_assignment);
    RUN_TEST(test_calc_pol_rec_side_effects);
    RUN_TEST(test_calc_random);
    RUN_TEST(test_calc_format_number);
    RUN_TEST(test_calc_syntax_errors);
    RUN_TEST(test_calc_financial_tvm);
    RUN_TEST(test_calc_financial_npv_irr);
    RUN_TEST(test_calc_financial_depreciation);
    RUN_TEST(test_calc_financial_errors);
    RUN_TEST(test_calc_dates);
    RUN_TEST(test_calc_date_today_roundtrip);
    RUN_TEST(test_calc_date_errors);
    UNITY_END();

    /* Import interchange parsers (components/command/import_commands.c
     * plus components/pim) plus the PIM render buffer tests. */
    UNITY_BEGIN();
    RUN_TEST(test_import_vcf_prop_split_plain);
    RUN_TEST(test_import_vcf_prop_split_params);
    RUN_TEST(test_import_vcf_prop_split_group);
    RUN_TEST(test_import_vcf_prop_split_first_colon);
    RUN_TEST(test_import_vcf_prop_split_rejects);
    RUN_TEST(test_import_json_unescape_basic);
    RUN_TEST(test_import_json_unescape_unicode);
    RUN_TEST(test_import_json_unescape_safety);
    RUN_TEST(test_import_ics_datetime_full);
    RUN_TEST(test_import_ics_datetime_forms);
    RUN_TEST(test_import_ics_datetime_rejects);
    RUN_TEST(test_pim_doc_init_write);
    RUN_TEST(test_pim_doc_growth);
    RUN_TEST(test_pim_doc_overflow_cap);
    RUN_TEST(test_pim_doc_ical_escape);
    RUN_TEST(test_pim_doc_ical_prop);
    RUN_TEST(test_pim_copy_trunc_basic);
    RUN_TEST(test_pim_db_key_index_safe);
    RUN_TEST(test_pim_mint_uid_shape);
    RUN_TEST(test_pim_merge_should_replace);
    RUN_TEST(test_pim_carddav_scan_prefixed);
    RUN_TEST(test_pim_carddav_scan_entities);
    RUN_TEST(test_pim_carddav_split_and_uid);
    RUN_TEST(test_pim_carddav_join_and_safe);
    RUN_TEST(test_pim_vcf_build_payload_identity);
    RUN_TEST(test_pim_bump_replaces_mtime);
    RUN_TEST(test_pim_bump_width_change);
    RUN_TEST(test_pim_bump_appends_mtime);
    RUN_TEST(test_pim_bump_csv_untouched);
    RUN_TEST(test_pim_bump_plain_and_limits);
    UNITY_END();

    /* `for /f` option parser / line splitter tests */
    UNITY_BEGIN();
    RUN_TEST(test_forf_options_defaults);
    RUN_TEST(test_forf_parse_options);
    RUN_TEST(test_forf_parse_star);
    RUN_TEST(test_forf_parse_errors);
    RUN_TEST(test_forf_split_line);
    RUN_TEST(test_forf_command_set);
    RUN_TEST(test_arg_apply_modifiers);
    UNITY_END();

    /* applib native-app runtime library tests */
    UNITY_BEGIN();
    RUN_TEST(test_applib_alloc_free);
    RUN_TEST(test_applib_calloc_zeroes);
    RUN_TEST(test_applib_realloc);
    RUN_TEST(test_applib_strdup);
    RUN_TEST(test_applib_strndup);
    RUN_TEST(test_applib_free_null);
    RUN_TEST(test_applib_time_helpers);
    RUN_TEST(test_applib_uptime_formatted);
    RUN_TEST(test_applib_sysinfo);
    RUN_TEST(test_applib_printf);
    RUN_TEST(test_applib_wifi_ops);
    RUN_TEST(test_applib_input_timeout);
    RUN_TEST(test_applib_state);
    RUN_TEST(test_applib_menu_primitives);
    RUN_TEST(test_applib_read_password);
    RUN_TEST(test_applib_app_mode);
    RUN_TEST(test_applib_env_ops);
    RUN_TEST(test_applib_app_registry);
    UNITY_END();

    /* Palm-OS-style database (components/db) tests — pure logic only; the
     * SD-backed operations are verified on hardware (see db_test.py). */
    UNITY_BEGIN();
    RUN_TEST(test_db_name_valid_basic);
    RUN_TEST(test_db_name_valid_rejects_bad);
    RUN_TEST(test_db_name_valid_length);
    RUN_TEST(test_db_field_get_basic);
    RUN_TEST(test_db_field_get_edges);
    UNITY_END();

    /* Alarm (components/alarm) pure time/recurrence helpers. */
    UNITY_BEGIN();
    RUN_TEST(test_alarm_recur_weekday_matches);
    RUN_TEST(test_alarm_advance_daily);
    RUN_TEST(test_alarm_advance_none);
    RUN_TEST(test_alarm_advance_weekly_all_days);
    RUN_TEST(test_alarm_advance_weekly_single_day);
    RUN_TEST(test_alarm_parse_valid);
    RUN_TEST(test_alarm_parse_invalid);
    RUN_TEST(test_alarm_advance_monthly_by_day);
    RUN_TEST(test_alarm_advance_monthly_nth);
    RUN_TEST(test_alarm_advance_yearly);
    RUN_TEST(test_alarm_advance_event_dispatch);
    RUN_TEST(test_alarm_event_render_parse_roundtrip);
    RUN_TEST(test_alarm_event_render_omits_identity_when_unsynced);
    RUN_TEST(test_alarm_event_parse_tolerates_missing_keys);
    UNITY_END();

    /* Modal option parsers (components/modal shared by all TUI verbs). */
    UNITY_BEGIN();
    RUN_TEST(test_modal_timeout_basic);
    RUN_TEST(test_modal_timeout_case_and_zero);
    RUN_TEST(test_modal_timeout_rejects);
    RUN_TEST(test_modal_var_basic);
    RUN_TEST(test_modal_var_rejects);
    RUN_TEST(test_modal_focus_clamp);
    RUN_TEST(test_modal_focus_move_basic);
    RUN_TEST(test_modal_focus_move_bounds_and_page);
    RUN_TEST(test_modal_focus_move_grid);
    RUN_TEST(test_modal_progress_percent);
    RUN_TEST(test_modal_session_stack_push_pop);
    RUN_TEST(test_modal_session_stack_suspend_resume);
    RUN_TEST(test_modal_session_stack_switch_find);
    RUN_TEST(test_modal_session_stack_bounds_and_focus);
    RUN_TEST(test_view_parse_basic);
    RUN_TEST(test_view_parse_defaults);
    RUN_TEST(test_view_parse_missing);
    UNITY_END();

    /* Extended memory + env isolation (components/batch/himem.c). */
    UNITY_BEGIN();
    RUN_TEST(test_himem_parse_size_plain);
    RUN_TEST(test_himem_parse_size_suffix);
    RUN_TEST(test_himem_parse_size_hex);
    RUN_TEST(test_himem_parse_size_rejects);
    RUN_TEST(test_himem_parse_handle);
    RUN_TEST(test_strutil_crc32_vectors);
    RUN_TEST(test_himem_alloc_free_bounds);
    RUN_TEST(test_himem_quota_and_owner);
    RUN_TEST(test_himem_env_overlay_isolation);
    UNITY_END();

    /* Batch sync + services (components/batch/sync.c, svc.c). */
    UNITY_BEGIN();
    RUN_TEST(test_sync_name_ok);
    RUN_TEST(test_sync_mutex_take_release);
    RUN_TEST(test_sync_mutex_foreign);
    RUN_TEST(test_sync_event_once_and_timeout);
    RUN_TEST(test_svc_registry_guards);
    RUN_TEST(test_svc_bg_slot_helpers);
    UNITY_END();

    /* Power helpers (components/command/power_commands.c). */
    UNITY_BEGIN();
    RUN_TEST(test_hardware_wifi_tone);
    RUN_TEST(test_hardware_imu_orientation);
    RUN_TEST(test_hardware_charge_state);
    RUN_TEST(test_hardware_bmp_header);
    RUN_TEST(test_hardware_rgb565_to_bgr24);
    RUN_TEST(test_audio_output_parse);
    RUN_TEST(test_audio_output_name);
    RUN_TEST(test_audio_route_resolve);
    RUN_TEST(test_audio_amp_should_enable);
    RUN_TEST(test_audio_mic_stats);
    RUN_TEST(test_audio_mic_goertzel);
    RUN_TEST(test_audio_wav_params_ok);
    RUN_TEST(test_power_parse_default);
    RUN_TEST(test_power_parse_valid);
    RUN_TEST(test_power_parse_clamp_and_reject);
    RUN_TEST(test_power_wake_cause_strings);
    RUN_TEST(test_power_deep_wake_gpio_eligibility);
    RUN_TEST(test_power_pack_present_below_present_is_absent);
    RUN_TEST(test_power_pack_present_in_range_is_immediate);
    RUN_TEST(test_power_pack_present_rail_band_needs_stable_window);
    RUN_TEST(test_power_pack_present_rail_band_unstable_is_absent);
    RUN_TEST(test_power_pack_present_chg_stat_corroboration);
    RUN_TEST(test_battery_soc_at_full);
    RUN_TEST(test_battery_soc_at_empty);
    RUN_TEST(test_battery_soc_midrange);
    RUN_TEST(test_battery_soc_monotonic);
    RUN_TEST(test_battery_soc_known_points);
    UNITY_END();

    /* BMP header writer (components/command/serial_commands.c). */
    UNITY_BEGIN();
    RUN_TEST(test_serial_bmp_headers);
    RUN_TEST(test_serial_bmp_headers_small);
    UNITY_END();

    /* Declarative screens (components/command/screen_commands.c). */
    UNITY_BEGIN();
    RUN_TEST(test_screen_split_basic);
    RUN_TEST(test_screen_split_trims_and_drops_empties);
    RUN_TEST(test_screen_split_bounds);
    RUN_TEST(test_screen_flow_select_errorlevel);
    RUN_TEST(test_screen_flow_select_value);
    RUN_TEST(test_screen_flow_select_order_and_bounds);
    RUN_TEST(test_gfind_hidden);
    RUN_TEST(test_gfind_store_dirs);
    RUN_TEST(test_gfind_ext_list);
    RUN_TEST(test_gfind_default_kinds);
    RUN_TEST(test_gfind_null_safe);
    UNITY_END();

    /* Headless-safe TUI state (components/tui). */
    UNITY_BEGIN();
    RUN_TEST(test_tui_default_color_roundtrip);
    RUN_TEST(test_tui_default_color_null_safe);
    RUN_TEST(test_tui_cursor_save_restore);
    RUN_TEST(test_tui_inactive_by_default);
    RUN_TEST(test_tui_rgb_to_dos_exact);
    RUN_TEST(test_tui_rgb_to_dos_nearest);
    RUN_TEST(test_tui_table_total_width);
    RUN_TEST(test_draw_hold_default_off);
    RUN_TEST(test_tui_table_parse_cursor);
    RUN_TEST(test_tui_table_parse_sel);
    RUN_TEST(test_tui_scroll_up_inactive_safe);
    RUN_TEST(test_tui_selftest_palette_clean);
    RUN_TEST(test_tui_selftest_coverage_clean);
    RUN_TEST(test_tui_selftest_metrics_clean);
    RUN_TEST(test_tui_selftest_check_clean);
    RUN_TEST(test_tui_bound_cell_inactive);
    RUN_TEST(test_tui_grid_resolve_portrait);
    RUN_TEST(test_tui_grid_resolve_landscape);
    RUN_TEST(test_tui_grid_resolve_tiny);

    RUN_TEST(test_ws_pane_add_close);
    RUN_TEST(test_ws_pane_duplicate_rejected);
    RUN_TEST(test_ws_pane_focus_cycle);
    RUN_TEST(test_ws_pane_hide_skips_focus);
    RUN_TEST(test_ws_pane_split);
    RUN_TEST(test_ws_pane_append_clear);
    RUN_TEST(test_ws_widget_add_remove);
    RUN_TEST(test_ws_widget_types);
    RUN_TEST(test_ws_hud_add_remove);
    RUN_TEST(test_ws_hud_refresh_cadence);
    RUN_TEST(test_ws_event_post_get_wait);
    RUN_TEST(test_ws_key_bind_unbind);
    RUN_TEST(test_ws_key_mode);
    RUN_TEST(test_ws_tap_add_hit);
    RUN_TEST(test_ws_workspace_reset);

    /* Modal layer (components/tui/tui_modal.c). */
    RUN_TEST(test_modal_init_reset);
    RUN_TEST(test_modal_mode_push_pop);
    RUN_TEST(test_modal_mode_switch);
    RUN_TEST(test_modal_bind_unbind);
    RUN_TEST(test_modal_chord_pending);
    RUN_TEST(test_modal_cmd_def_run);
    RUN_TEST(test_modal_scope_save_restore);
    RUN_TEST(test_modal_guard_set_get);
    RUN_TEST(test_modal_dialog_push_pop);
    RUN_TEST(test_modal_macro_record_replay);
    RUN_TEST(test_modal_repeat);

    UNITY_END();

    /* RAM clipboard (components/shell). */
    UNITY_BEGIN();
    RUN_TEST(test_clipboard_set_get);
    RUN_TEST(test_clipboard_empty_and_null);
    RUN_TEST(test_clipboard_file_flag);
    RUN_TEST(test_clipboard_copy_transcript);
    UNITY_END();

    /* Shared selection core (components/selection): the range model, cell
     * assembly and commit sink the TUI page, transcript and pagers share. */
    UNITY_BEGIN();
    RUN_TEST(test_selection_range_normalize);
    RUN_TEST(test_selection_assembly_joins_rows);
    RUN_TEST(test_selection_assembly_trims_trailing_blanks);
    RUN_TEST(test_selection_assembly_keeps_inner_blanks);
    RUN_TEST(test_selection_copy_commits_once);
    RUN_TEST(test_selection_copy_empty_is_not_committed);
    RUN_TEST(test_selection_text_span_crosses_lines);
    RUN_TEST(test_selection_text_span_trims_line_blanks);
    RUN_TEST(test_selection_text_span_rejects_empty);
    RUN_TEST(test_selection_text_span_from_range);
    RUN_TEST(test_selection_row_col_roundtrip);
    RUN_TEST(test_selection_utf8_indices);
    UNITY_END();

    /* History file format (components/shell helpers). */
    UNITY_BEGIN();
    RUN_TEST(test_history_file_roundtrip);
    RUN_TEST(test_history_file_skips_blanks);
    RUN_TEST(test_history_file_null_stream);
    UNITY_END();

    /* Completion providers + reverse-search matching (components/command,
     * components/shell). */
    UNITY_BEGIN();
    RUN_TEST(test_completion_empty_line);
    RUN_TEST(test_completion_first_token_includes_help_names);
    RUN_TEST(test_completion_match_index_bounds);
    RUN_TEST(test_ghost_first_token_prefix);
    RUN_TEST(test_ghost_usage_flag);
    RUN_TEST(test_history_search_matches_basic);
    RUN_TEST(test_history_search_matches_null);
    RUN_TEST(test_history_generation_advances);
    UNITY_END();

    /* Markdown rendering (components/markdown). */
    UNITY_BEGIN();
    RUN_TEST(test_markdown_plain_passthrough);
    RUN_TEST(test_markdown_emphasis);
    RUN_TEST(test_markdown_links);
    RUN_TEST(test_markdown_blocks);
    RUN_TEST(test_markdown_doc_tables);
    RUN_TEST(test_markdown_doc_fences);
    RUN_TEST(test_markdown_display_width);
    RUN_TEST(test_markdown_render_html);
    RUN_TEST(test_markdown_render_html_page);
    RUN_TEST(test_markdown_html_lists);
    RUN_TEST(test_markdown_html_table);
    RUN_TEST(test_markdown_html_inline);
    RUN_TEST(test_markdown_html_links_images);
    RUN_TEST(test_markdown_html_heading_fence);
    RUN_TEST(test_markdown_html_measure);
    RUN_TEST(test_markdown_print_widths);
    RUN_TEST(test_markdown_render_print);
    RUN_TEST(test_markdown_strip_ansi);
    RUN_TEST(test_markdown_auto_toggle);
    RUN_TEST(test_markdown_expand_form_feeds);
    RUN_TEST(test_html_render_basic);
    RUN_TEST(test_html_render_entities);
    RUN_TEST(test_html_render_lists);
    RUN_TEST(test_html_render_nested_list);
    RUN_TEST(test_html_render_table);
    RUN_TEST(test_html_render_links_images);
    RUN_TEST(test_html_render_skips_head_script_style);
    RUN_TEST(test_html_render_pre_preserves);
    RUN_TEST(test_html_render_comment_and_doctype);
    RUN_TEST(test_html_render_blockquote);
    RUN_TEST(test_html_render_measure_and_truncate);
    RUN_TEST(test_html_render_malformed_is_tolerated);
    RUN_TEST(test_dom_canvas_attributes);
    RUN_TEST(test_html_canvas_fallback_ansi);
    RUN_TEST(test_dom_raw_text_script_style);
    RUN_TEST(test_html_long_attribute_does_not_leak);
    RUN_TEST(test_css_comments_are_skipped);
    RUN_TEST(test_dom_html5_form_controls);
    RUN_TEST(test_dom_html5_semantic_and_grid);
    RUN_TEST(test_dom_css_layout_properties);
    RUN_TEST(test_css_visual_subset);
    RUN_TEST(test_css_extended_selectors);
    RUN_TEST(test_dom_event_dispatch_hook);
    RUN_TEST(test_html_reader_form_controls);
    RUN_TEST(test_dom_render_canvas_fallback);
    RUN_TEST(test_dom_render_canvas_bitmap);
    RUN_TEST(test_dom_css_background_properties);
    RUN_TEST(test_dom_render_fill_bg_callback);
    RUN_TEST(test_dom_background_alpha);
    RUN_TEST(test_dom_transparent_skips_fill);
    RUN_TEST(test_dom_opacity_multiplies_fill);
    RUN_TEST(test_dom_render_text_alpha_composited);
    RUN_TEST(test_dom_render_main_focus);
    RUN_TEST(test_dom_render_depth_cap_keeps_text);
    UNITY_END();

    /* File-type registry (components/filetype). */
    UNITY_BEGIN();
    RUN_TEST(test_filetype_batch);
    RUN_TEST(test_filetype_markdown);
    RUN_TEST(test_filetype_json_text);
    RUN_TEST(test_filetype_unknown);
    RUN_TEST(test_filetype_image);
    RUN_TEST(test_filetype_html);
    RUN_TEST(test_filetype_has_extension);
    UNITY_END();

    /* JSON validate/pretty core (command component). */
    UNITY_BEGIN();
    RUN_TEST(test_json_validate_ok);
    RUN_TEST(test_json_validate_bad);
    RUN_TEST(test_json_pretty);
    UNITY_END();

    /* RGB565 raster core (components/gfx). */
    UNITY_BEGIN();
    RUN_TEST(test_gfx_rgb_to_565);
    RUN_TEST(test_gfx_alloc_bounds);
    RUN_TEST(test_gfx_pixel_clip);
    RUN_TEST(test_gfx_line_endpoints);
    RUN_TEST(test_gfx_rect_fill_and_border);
    RUN_TEST(test_gfx_circle_outline_and_fill);
    RUN_TEST(test_gfx_bmp_parse_ok);
    RUN_TEST(test_gfx_bmp_parse_rejects);
    RUN_TEST(test_gfx_bmp_decode_565);
    RUN_TEST(test_gfx_bmp_ex_32bit_top_down);
    RUN_TEST(test_gfx_bmp_ex_large_and_scaled);
    RUN_TEST(test_gfx_bmp_fit);
    RUN_TEST(test_gfx_blit_scaled);
    RUN_TEST(test_gfx_rotate_cw);
    RUN_TEST(test_gfx_blit_clip_transparent);
    RUN_TEST(test_gfx_565_to_888_row);
    RUN_TEST(test_gfx_hline_vline_clip);
    RUN_TEST(test_gfx_triangle_fill_outline);
    RUN_TEST(test_gfx_polygon_fill_outline);
    RUN_TEST(test_gfx_ellipse);
    RUN_TEST(test_gfx_flood_fill);
    RUN_TEST(test_gfx_font_table);
    RUN_TEST(test_gfx_font_extended);
    RUN_TEST(test_gfx_text_render);
    RUN_TEST(test_gfx_view_map);
    RUN_TEST(test_gfx_view_clip_line);
    RUN_TEST(test_gfx_view_line_draws);
    RUN_TEST(test_gfx_view_nice_step);
    RUN_TEST(test_gfx_frame_stats_intervals);
    RUN_TEST(test_gfx_frame_stats_dropped);
    RUN_TEST(test_gfx_blend_565);
    RUN_TEST(test_gfx_line_aa);
    RUN_TEST(test_gfx_circle_aa);
    RUN_TEST(test_gfx_rect_aa);
    RUN_TEST(test_gfx_gradient);
    RUN_TEST(test_gfx_blit_atlas);
    RUN_TEST(test_gfx_composite);
    RUN_TEST(test_gfx_dither_to_dos);
    RUN_TEST(test_gfx_surface_to_dos_cells);
    RUN_TEST(test_gfx_blend_565_q10);
    RUN_TEST(test_gfx_surface_composite_q10);
    RUN_TEST(test_gfx_surface_gradient_stops);
    RUN_TEST(test_gfx_surface_sample_bilinear);
    RUN_TEST(test_gfx_surface_blit_scaled_smooth);
    RUN_TEST(test_gfx_vga_capability);
    UNITY_END();

    /* Asset manifest core (command component). */
    UNITY_BEGIN();
    RUN_TEST(test_asset_crc32_vectors);
    RUN_TEST(test_asset_parse_ok);
    RUN_TEST(test_asset_parse_skip);
    RUN_TEST(test_asset_parse_bad);
    UNITY_END();

    /* CSV grid core (storage parser + command ref substitution). */
    UNITY_BEGIN();
    RUN_TEST(test_csv_split_simple);
    RUN_TEST(test_csv_split_quoted);
    RUN_TEST(test_csv_split_empty);
    RUN_TEST(test_csv_split_over_max);
    RUN_TEST(test_csv_split_exhaustion);
    RUN_TEST(test_csv_substitute_refs);
    RUN_TEST(test_csv_substitute_ranges);
    RUN_TEST(test_csv_format_field);
    RUN_TEST(test_csv_split_quoted_newline);
    RUN_TEST(test_csv_next_record_multiline);
    RUN_TEST(test_csv_quote_field_shared);
    RUN_TEST(test_shell_key_fifo_empty);
    RUN_TEST(test_shell_key_fifo_order);
    RUN_TEST(test_shell_key_fifo_modifiers);
    RUN_TEST(test_shell_key_fifo_wrap);
    RUN_TEST(test_shell_key_fifo_full);
    RUN_TEST(test_shell_key_fifo_reset);
    RUN_TEST(test_shell_key_fifo_null);
    RUN_TEST(test_bind_set_and_lookup);
    RUN_TEST(test_bind_rejects_non_fkey);
    RUN_TEST(test_bind_get_by_index);
    RUN_TEST(test_bind_chord_set_and_lookup);
    RUN_TEST(test_bind_chord_rejects);
    RUN_TEST(test_macro_idle_paths);
    RUN_TEST(test_macro_record_and_exclude);
    RUN_TEST(test_macro_record_overflow);
    RUN_TEST(test_macro_double_record);
    RUN_TEST(test_trap_install_and_clear);
    RUN_TEST(test_trap_raise_publishes_ordinary_variables);
    RUN_TEST(test_trap_fire_is_one_shot);
    RUN_TEST(test_trap_ignores_success);
    RUN_TEST(test_native_payload_header_parse);
    RUN_TEST(test_native_payload_bounds_rejection);
    RUN_TEST(test_native_payload_arch_abi_mismatch);
    RUN_TEST(test_native_payload_truncated_payload);
    RUN_TEST(test_native_payload_no_verifier_degradation);
    RUN_TEST(test_native_payload_crc_rejection);
    RUN_TEST(test_native_payload_reserved_and_api_set);
    RUN_TEST(test_native_payload_verifier_queries);
    RUN_TEST(test_native_payload_full_verify_with_hooks);
    RUN_TEST(test_native_payload_hash_and_signature_rejection);
    RUN_TEST(test_native_exec_export_table_parse);
    RUN_TEST(test_native_exec_export_table_rejects);
    RUN_TEST(test_native_exec_api_bits);
    RUN_TEST(test_native_exec_plan_header_and_abi_verdicts);
    RUN_TEST(test_native_exec_inspect_full_verify);
    RUN_TEST(test_tui_frame_diff_and_commit);
    RUN_TEST(test_tui_frame_dirty_rect_helpers);
    RUN_TEST(test_tui_frame_render_markup);
    RUN_TEST(test_tui_frame_render_runs);
    RUN_TEST(test_tui_frame_color_palette);
    RUN_TEST(test_tui_layout_rects);
    RUN_TEST(test_tui_scroll_clamp_and_focus_wrap);
    RUN_TEST(test_tui_widget_focus_and_scroll_regions);
    RUN_TEST(test_tui_widgets_route_uses_modal_and_events);
    RUN_TEST(test_crypt_derive_deterministic);
    RUN_TEST(test_crypt_mem_roundtrip);
    RUN_TEST(test_crypt_mem_rejects);
    RUN_TEST(test_p4crypto_random_and_zero);
    RUN_TEST(test_p4crypto_ct_equal);
    RUN_TEST(test_p4crypto_gcm_wrap_roundtrip);
    RUN_TEST(test_vault_generate_password_shape);
    RUN_TEST(test_vault_generate_password_clamps);
    RUN_TEST(test_vault_locked_guards);
    RUN_TEST(test_vault_argument_validation);
    RUN_TEST(test_hid_ascii_letters);
    RUN_TEST(test_hid_ascii_digits);
    RUN_TEST(test_hid_ascii_shifted_symbols);
    RUN_TEST(test_hid_ascii_unsupported);
    RUN_TEST(test_hid_registry);
    RUN_TEST(test_sw_aes256_block_kat);
    RUN_TEST(test_sw_gcm_empty_vector);
    RUN_TEST(test_sw_gcm_16zero_vector);
    RUN_TEST(test_sw_gcm_ref3_vector);
    RUN_TEST(test_sw_gcm_hw_crosscheck);
    RUN_TEST(test_sw_gcm_64zero_vector);
    RUN_TEST(test_tcp_parse_target_ok);
    RUN_TEST(test_tcp_parse_target_rejects);
    RUN_TEST(test_tcp_unescape);
    RUN_TEST(test_tcp_sanitize);
    RUN_TEST(test_netsvc_remaining_roundtrip);
    RUN_TEST(test_netsvc_connect_codec);
    RUN_TEST(test_netsvc_publish_codec);
    RUN_TEST(test_netsvc_subscribe_codec);
    RUN_TEST(test_netsvc_topic_matches);
    RUN_TEST(test_netsvc_backoff);
    RUN_TEST(test_netsvc_outbox_codec);
    RUN_TEST(test_userial_parse_id_ok);
    RUN_TEST(test_userial_parse_id_rejects);
    RUN_TEST(test_userial_parse_coding_defaults);
    RUN_TEST(test_userial_parse_coding_values);
    RUN_TEST(test_userial_parse_coding_rejects);
    UNITY_END();

    /* Package helpers (command component). */
    UNITY_BEGIN();
    RUN_TEST(test_pkg_app_name_from_appinfo_ok);
    RUN_TEST(test_pkg_app_name_from_appinfo_bad);
    RUN_TEST(test_pkg_sign_line);
    RUN_TEST(test_pkg_sign_canonical);
    RUN_TEST(test_pkg_sign_hash);
    RUN_TEST(test_pkg_sign_verify);
    RUN_TEST(test_pkg_sign_check_manifest);
    RUN_TEST(test_pkg_sign_stock_manifest);
    RUN_TEST(test_pkg_version_compare);
    RUN_TEST(test_pkg_requires_parse);
    RUN_TEST(test_pkg_sanitize_pipe_field);
    RUN_TEST(test_pkg_services_parse);
    RUN_TEST(test_store_path_parse);
    UNITY_END();

    /* RSS store: pure record editors + CONFIG.SYS directive parser. */
    UNITY_BEGIN();
    RUN_TEST(test_rss_store_name_ok);
    RUN_TEST(test_rss_store_record_roundtrip);
    RUN_TEST(test_rss_store_record_no_auth);
    RUN_TEST(test_rss_store_record_rejects);
    RUN_TEST(test_rss_store_render_rejects_separator);
    RUN_TEST(test_rss_store_read_line);
    RUN_TEST(test_rss_store_directives);
    RUN_TEST(test_rss_opml_parse_standard);
    RUN_TEST(test_rss_opml_parse_extensions);
    RUN_TEST(test_rss_opml_parse_sanitizes_names);
    RUN_TEST(test_rss_opml_parse_limits_and_duplicates);
    RUN_TEST(test_rss_opml_parse_rejects);
    RUN_TEST(test_rss_opml_parse_bounds);
    RUN_TEST(test_rss_opml_write_null_safe);
    UNITY_END();

    /* Browser PSRAM caches: image round-trip/miss/LRU/clear and the page cache's
     * no-page degradation path. */
    UNITY_BEGIN();
    RUN_TEST(test_browser_image_cache_roundtrip);
    RUN_TEST(test_browser_image_cache_miss_and_null);
    RUN_TEST(test_browser_image_cache_refresh_in_place);
    RUN_TEST(test_browser_image_cache_lru_eviction);
    RUN_TEST(test_browser_image_cache_clear);
    RUN_TEST(test_browser_page_cache_degrades_without_a_page);
    /* Needs a live page: runs after the no-page cache test above. */
    RUN_TEST(test_tui_page_shot_bounds);
    UNITY_END();

    /* Image decode probe (imgdec component). */
    UNITY_BEGIN();
    RUN_TEST(test_imgdec_probe_all);
    RUN_TEST(test_imgdec_probe_rejects_out_of_range);
    RUN_TEST(test_imgdec_rgb565_conversion);
    RUN_TEST(test_imgdec_probe_bmp_dims);
    RUN_TEST(test_usb_hid_layout_real_mouse);
    RUN_TEST(test_usb_hid_layout_extract_report);
    RUN_TEST(test_usb_hid_layout_extract_axis_extremes);
    RUN_TEST(test_usb_hid_layout_without_wheel);
    RUN_TEST(test_usb_hid_layout_report_id);
    RUN_TEST(test_usb_hid_layout_rejects_bad_descriptor);
    RUN_TEST(test_usb_consumer_array_layout);
    RUN_TEST(test_usb_consumer_variable_layout);
    RUN_TEST(test_usb_consumer_rejects_bad_descriptor);
    RUN_TEST(test_jsengine_allocator_usable_size_matches_request);
    RUN_TEST(test_js_canvas_fill_rect_and_clear);
    RUN_TEST(test_js_canvas_global_alpha);
    RUN_TEST(test_js_canvas_transform_translate_scale);
    RUN_TEST(test_js_canvas_stroke_rect_border);
    RUN_TEST(test_js_canvas_path_fill_and_arc);
    RUN_TEST(test_js_canvas_text_and_measure);
    RUN_TEST(test_js_canvas_resize_resets_bitmap);
    RUN_TEST(test_js_canvas_snapshot_downsample);
    RUN_TEST(test_js_canvas_parse_color);
    RUN_TEST(test_js_canvas_linear_gradient_rect);
    RUN_TEST(test_js_canvas_rounded_rect_shadow);
    RUN_TEST(test_css_color_hex_forms);
    RUN_TEST(test_css_color_rgb_and_alpha);
    RUN_TEST(test_css_color_transparent_and_named);
    RUN_TEST(test_css_color_dos_quantisation);
    RUN_TEST(test_css_color_blend);
    RUN_TEST(test_css_color_is_the_canvas_parser);
    RUN_TEST(test_emoji_detects_ranges);
    RUN_TEST(test_emoji_detects_modifiers);
    RUN_TEST(test_emoji_fallback_map);
    RUN_TEST(test_emoji_utf8_round_trip);
    RUN_TEST(test_emoji_fallback_is_valid_utf8);
    RUN_TEST(test_emoji_glyphs_are_in_font);
    UNITY_END();

    /* Theme registry (font component). */
    UNITY_BEGIN();
    RUN_TEST(test_theme_registry);
    RUN_TEST(test_theme_lookup);
    RUN_TEST(test_theme_set_and_active);
    UNITY_END();

    /* Header layout policy (header component). */
    UNITY_BEGIN();
    RUN_TEST(test_header_layout_all_full);
    RUN_TEST(test_header_layout_compacts_sides);
    RUN_TEST(test_header_layout_center_yields_first);
    RUN_TEST(test_header_layout_requests_smaller_font);
    RUN_TEST(test_header_layout_degenerate);
    RUN_TEST(test_header_status_glyphs);
    RUN_TEST(test_header_status_wifi);
    RUN_TEST(test_header_status_bt_usb);
    RUN_TEST(test_header_status_sd);
    RUN_TEST(test_header_status_system_tone);
    RUN_TEST(test_header_notify_queue_fifo);
    RUN_TEST(test_header_notify_queue_overflow_drops_oldest);
    RUN_TEST(test_header_notify_queue_clear_and_blank);
    RUN_TEST(test_header_refresh_priority);
    RUN_TEST(test_header_refresh_clock_and_idle_off);
    RUN_TEST(test_clock_format_hm_snapshot);
    RUN_TEST(test_clock_timer_start_stop);
    RUN_TEST(test_clock_timer_lap_and_status);
    RUN_TEST(test_clock_timer_usage_and_restart);
    RUN_TEST(test_clock_rtc_restore_math);
    RUN_TEST(test_clock_rtc_bcd);
    RUN_TEST(test_browser_render_heading_and_paragraph);
    RUN_TEST(test_browser_render_link_is_colored);
    RUN_TEST(test_browser_render_image_alt_text);
    RUN_TEST(test_browser_render_list_items);
    RUN_TEST(test_browser_render_null_and_empty_are_safe);
    RUN_TEST(test_browser_render_reinit_does_not_leak);
    RUN_TEST(test_locale_date_orders);
    RUN_TEST(test_locale_time_24h_and_12h);
    RUN_TEST(test_locale_number_thousands_separator);
    RUN_TEST(test_locale_get_set_name_and_bounds);
    RUN_TEST(test_locale_parse_names_and_codes);
    RUN_TEST(test_cookie_store_and_scope);
    RUN_TEST(test_cookie_delete_and_clear);
    RUN_TEST(test_cookie_rejects_malformed_headers);
    RUN_TEST(test_cookie_expiry_is_honoured);
    RUN_TEST(test_cookie_capacity_eviction);
    RUN_TEST(test_error_code_string_known);
    RUN_TEST(test_error_code_string_unknown);
    RUN_TEST(test_error_code_string_never_null);
    UNITY_END();

    /* USTAR archive core (components/archive). */
    UNITY_BEGIN();
    RUN_TEST(test_archive_crc32_reference);
    RUN_TEST(test_archive_crc32_incremental);
    RUN_TEST(test_archive_octal_roundtrip);
    RUN_TEST(test_archive_unoctal_rejects);
    RUN_TEST(test_archive_header_roundtrip);
    RUN_TEST(test_archive_header_dir_and_split);
    RUN_TEST(test_archive_header_rejects);
    RUN_TEST(test_archive_entry_fits);
    RUN_TEST(test_archive_path_safe);
    UNITY_END();

    /* Pure video / EPUB-nav / archive-machine cores (components/video). */
    UNITY_BEGIN();
    RUN_TEST(test_video_fps_parse_and_interval);
    RUN_TEST(test_video_options_parse_flags);
    RUN_TEST(test_video_frame_order_and_dedup);
    RUN_TEST(test_video_manifest_and_cursor);
    RUN_TEST(test_video_epub_toc_spine_edges);
    RUN_TEST(test_video_archive_machine_row_bounds);
    RUN_TEST(test_engine3d_math_basics);
    RUN_TEST(test_engine3d_inverse_affine);
    RUN_TEST(test_engine3d_init_and_shade_ramp);
    RUN_TEST(test_engine3d_mesh_bounds);
    RUN_TEST(test_engine3d_backface_cull);
    RUN_TEST(test_engine3d_depth_order);
    RUN_TEST(test_engine3d_wire_and_clip);
    UNITY_END();

    /* CAS / CHAT / EPUB suites. These were Unity TEST_CASE(...) blocks, but
     * nothing pulled those objects out of libmain.a, so the self-registration
     * constructor never ran and the tests silently never executed. They are
     * now explicit functions + RUN_TEST entries (see the extern block above). */

    /* CAS suite (formerly TEST_CASE; now linked and run). */
    UNITY_BEGIN();
    RUN_TEST(test_cas_01);
    RUN_TEST(test_cas_02);
    RUN_TEST(test_cas_03);
    RUN_TEST(test_cas_04);
    RUN_TEST(test_cas_05);
    RUN_TEST(test_cas_06);
    RUN_TEST(test_cas_07);
    RUN_TEST(test_cas_08);
    RUN_TEST(test_cas_09);
    RUN_TEST(test_cas_10);
    RUN_TEST(test_cas_11);
    RUN_TEST(test_cas_12);
    RUN_TEST(test_cas_13);
    RUN_TEST(test_cas_14);
    RUN_TEST(test_cas_15);
    RUN_TEST(test_cas_16);
    RUN_TEST(test_cas_17);
    RUN_TEST(test_cas_18);
    RUN_TEST(test_cas_19);
    RUN_TEST(test_cas_20);
    RUN_TEST(test_cas_21);
    RUN_TEST(test_cas_22);
    RUN_TEST(test_cas_23);
    RUN_TEST(test_cas_24);
    RUN_TEST(test_cas_25);
    RUN_TEST(test_cas_26);
    RUN_TEST(test_cas_27);
    RUN_TEST(test_cas_28);
    RUN_TEST(test_cas_29);
    RUN_TEST(test_cas_30);
    RUN_TEST(test_cas_31);
    RUN_TEST(test_cas_32);
    RUN_TEST(test_cas_33);
    RUN_TEST(test_cas_34);
    RUN_TEST(test_cas_35);
    RUN_TEST(test_cas_36);
    RUN_TEST(test_cas_37);
    RUN_TEST(test_cas_38);
    RUN_TEST(test_cas_39);
    RUN_TEST(test_cas_40);
    UNITY_END();

    /* CHAT suite (formerly TEST_CASE; now linked and run). */
    UNITY_BEGIN();
    RUN_TEST(test_chat_01);
    RUN_TEST(test_chat_02);
    RUN_TEST(test_chat_03);
    RUN_TEST(test_chat_04);
    UNITY_END();

    /* EPUB suite (formerly TEST_CASE; now linked and run). */
    UNITY_BEGIN();
    RUN_TEST(test_epub_01);
    RUN_TEST(test_epub_02);
    RUN_TEST(test_epub_03);
    RUN_TEST(test_epub_04);
    RUN_TEST(test_epub_05);
    RUN_TEST(test_epub_06);
    RUN_TEST(test_epub_07);
    RUN_TEST(test_epub_08);
    UNITY_END();

    printf("\n=== All tests completed ===\n");
}