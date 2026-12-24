// The key table of the help screen (v0.99.34): see help_table.h.
#include "help_table.h"

#include <algorithm>
#include <cstring>

namespace og::ui {

namespace {

using W = HelpWhen;

// --- The keys of each kind of page: the key caps ("|" between two), what they do -----

constexpr HelpKey kKeys_play[] = {
    {"A–L|W–P", "k.play_notes"},
    {"SPACE", "k.sustain"},
    {"N|M", "k.octave"},
    {"V|B", "k.transpose"},
    {"Z|X", "k.bend"},
    {"C", "k.porta"},
    {"9|0", "k.patch"},
    {"1|2|3", "k.mute"},
    {"DEL", "k.panic"},
    {"Shift+ENTER", "k.tap"},
};
constexpr HelpKey kKeys_keys[] = {
    {"A–L|W–P", "k.play_notes"},
    {"SPACE", "k.sustain"},
    {"N|M", "k.octave"},
    {"V|B", "k.transpose"},
    {"Z|X", "k.bend"},
    {"C", "k.porta"},
    {"9|0", "k.patch"},
    {"DEL", "k.panic"},
    {"fn+F Z X C", "k.arrows"},
    {"ctrl", "k.keys_off"},
};
constexpr HelpKey kKeys_colpages[] = {
    {"F↑|X↓", "k.pages"},
    {"C→|ENTER", "k.pagein"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_rowpages[] = {
    {"Z←|C→", "k.pages"},
    {"ENTER", "k.pagein"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_patchpages[] = {
    {"Z←|C→", "k.pages"},
    {"F↑|ENTER", "k.pagein"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_smppages[] = {
    {"F↑|X↓", "k.pages"},
    {"C→|ENTER", "k.pagein"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_body[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.open"},
    {"DEL", "k.reset"},
    {"ESC", "k.leftcol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_op[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"DEL", "k.reset"},
    {"ESC", "k.oplist"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_tapeset[] = {
    {"F↑|X↓", "k.choose"},
    {"Z←|C→", "k.sides"},
    {"ENTER", "k.load"},
    {"SPACE", "k.preview"},
    {"DEL", "k.clear_del"},
    {"ESC", "k.close"},
};
constexpr HelpKey kKeys_tapelist[] = {
    {"F↑|X↓", "k.tape_sel"},
    {"Z←|C→", "k.tape_root"},
    {"ENTER", "k.tape_move"},
    {"SPACE", "k.preview"},
    {"DEL", "k.del2"},
    {"ESC", "k.back"},
};
constexpr HelpKey kKeys_tapeauto[] = {
    {"F↑|X↓", "k.folder_sel"},
    {"ENTER", "k.auto_go"},
    {"ESC", "k.cancel"},
};
constexpr HelpKey kKeys_zones[] = {
    {"F↑|X↓", "k.zone_sel"},
    {"ENTER", "k.zone_rows"},
    {"SPACE", "k.preview"},
    {"DEL", "k.del2"},
    {"ESC", "k.back"},
};
constexpr HelpKey kKeys_pick[] = {
    {"F↑|X↓", "k.choose_fast"},
    {"Z←|C→", "k.folder_lr"},
    {"ENTER", "k.decide"},
    {"Shift+ENTER", "k.mark"},
    {"SPACE", "k.preview"},
    {"DEL", "k.folder_up"},
    {"ESC", "k.cancel"},
};
constexpr HelpKey kKeys_vpath[] = {
    {"Z←|C→", "k.pt_lr"},
    {"F↑|X↓", "k.pt_ud"},
    {"Shift+Z C", "k.pt_time"},
    {"DEL", "k.pt_home"},
    {"ESC", "k.done"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_cvedit[] = {
    {"Z←|C→", "k.cv_pt"},
    {"F↑|X↓", "k.cv_db"},
    {"Shift+Z C", "k.cv_hz"},
    {"DEL", "k.cv_zero"},
    {"ESC|ENTER", "k.done"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_mod[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"DEL", "k.reset"},
    {"ESC", "k.pagecol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_matrix[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.mx_col"},
    {"DEL", "k.mx_del"},
    {"ESC", "k.pagecol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_arp[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.tempo_tap"},
    {"ESC", "k.pagecol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_step[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.step_onoff"},
    {"ESC", "k.pagecol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_perf[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ESC", "k.pagecol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_loop[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.onoff_rows"},
    {"ESC", "k.pagecol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_fxpads[] = {
    {"F↑|Z←|X↓|C→", "k.fx_sel"},
    {"ENTER", "k.fx_open"},
    {"fn+1–7", "k.fx_fn"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_fxunit[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ESC", "k.fx_list"},
    {"fn+1–7", "k.fx_fn"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_imgcat[] = {
    {"F↑|Z←|X↓|C→", "k.img_sel"},
    {"ENTER", "k.img_open"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_chooser[] = {
    {"F↑|X↓", "k.choose"},
    {"ENTER", "k.decide"},
    {"ESC", "k.cancel"},
};
constexpr HelpKey kKeys_presets[] = {
    {"F↑|X↓", "k.choose"},
    {"ENTER", "k.preset_go"},
    {"ESC", "k.close"},
};
constexpr HelpKey kKeys_camera[] = {
    {"ENTER", "k.shoot"},
    {"ESC", "k.back"},
};
constexpr HelpKey kKeys_shot[] = {
    {"ENTER", "k.use"},
    {"ESC", "k.retake"},
};
constexpr HelpKey kKeys_imgtabs[] = {
    {"Z←|C→", "k.panel_sel"},
    {"ENTER", "k.panel_in"},
    {"ESC", "k.back"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_develop[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"DEL", "k.reset"},
    {"ESC", "k.panel_tabs"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_imgcurve[] = {
    {"Z←|C→", "k.pt_lr"},
    {"F↑|X↓", "k.pt_ud"},
    {"Shift", "k.big"},
    {"DEL", "k.diag"},
    {"ESC", "k.panel_tabs"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_files[] = {
    {"F↑|X↓", "k.choose_fast"},
    {"Z←", "k.folder_up"},
    {"ENTER", "k.smp_open"},
    {"SPACE", "k.preview"},
    {"DEL", "k.del_ask"},
    {"ESC", "k.leftcol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_rec[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.rec_go"},
    {"ESC", "k.leftcol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_take[] = {
    {"ENTER", "k.save"},
    {"DEL", "k.discard"},
    {"SPACE", "k.preview"},
    {"ESC", "k.leftcol"},
    {"ctrl", "k.keys"},
};
constexpr HelpKey kKeys_smpedit[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.ed_listen"},
    {"SPACE", "k.ed_plain"},
    {"DEL", "k.ed_revert"},
    {"ESC", "k.leftcol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_smpempty[] = {
    {"FILES", "k.ed_first"},
    {"ESC", "k.leftcol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_table[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.tb_listen"},
    {"SPACE", "k.ed_plain"},
    {"ESC", "k.leftcol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_missing[] = {
    {"F↑|X↓", "k.mi_sel"},
    {"Z←|C→", "k.mi_cand"},
    {"ENTER", "k.mi_fix"},
    {"Shift+ENTER", "k.mi_all"},
    {"ESC", "k.leftcol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_list[] = {
    {"F↑|X↓", "k.p_sel"},
    {"Z←", "k.p_cat"},
    {"ENTER", "k.load"},
    {"SPACE", "k.p_listen"},
    {"A–P|sym+N", "k.p_search"},
    {"DEL", "k.del_ask"},
    {"ESC", "k.p_esc"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_cats[] = {
    {"F↑|X↓", "k.cat_sel"},
    {"C→|ENTER", "k.cat_list"},
    {"SPACE", "k.p_listen"},
    {"A–P|sym+N", "k.p_search"},
    {"ESC", "k.pagecol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_chips[] = {
    {"Z←|C→", "k.chip_sel"},
    {"ENTER", "k.chip_go"},
    {"X↓|ESC", "k.cat_list"},
    {"SPACE", "k.p_listen"},
    {"A–P|sym+N", "k.p_search"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_menu[] = {
    {"F↑|X↓", "k.choose"},
    {"ENTER", "k.menu_go"},
    {"ESC", "k.close"},
};
constexpr HelpKey kKeys_save[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.sv_val"},
    {"ENTER", "k.sv_enter"},
    {"DEL", "k.sv_del"},
    {"ESC", "k.sv_back"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_card[] = {
    {"4|5", "k.soft"},
    {"ESC", "k.pagecol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_waves[] = {
    {"F↑|Z←|X↓|C→", "k.wv_sel"},
    {"ENTER", "k.wv_in"},
    {"ESC", "k.pagecol"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_waverow[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ESC|ENTER", "k.done"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_midi[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.learn_open"},
    {"DEL", "k.learn_del"},
    {"ESC", "k.leftcol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_set[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ESC", "k.leftcol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_setpad[] = {
    {"F↑|X↓", "k.row"},
    {"Z←|C→", "k.val"},
    {"ENTER", "k.set_do"},
    {"ESC", "k.leftcol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_language[] = {
    {"F↑|X↓", "k.row"},
    {"ENTER", "k.lang_go"},
    {"ESC", "k.leftcol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_info[] = {
    {"4|5|8", "k.soft"},
    {"ESC", "k.leftcol"},
    {"SPACE", "k.listen"},
    {"Shift+SPACE", "k.listen_keep"},
    {"ctrl", "k.keys"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kKeys_license[] = {
    {"F↑|X↓", "k.scroll"},
    {"ESC", "k.close"},
};
constexpr HelpKey kKeys_reset[] = {
    {"F↑|X↓", "k.choose"},
    {"ENTER", "k.menu_go"},
    {"ESC", "k.back"},
};
constexpr HelpKey kKeys_web[] = {
    {"Z←|C→|ENTER", "k.web_onoff"},
    {"ESC", "k.back"},
};
constexpr HelpKey kKeys_patchpick[] = {
    {"F↑|X↓", "k.choose_fast"},
    {"A–P", "k.pp_letter"},
    {"Z←|C→", "k.pp_time"},
    {"ENTER", "k.decide"},
    {"ESC", "k.cancel"},
};

// On every screen; and with fn held.
constexpr HelpKey kAny[] = {
    {"TAB", "k.a_tab"},
    {"ESC", "k.back"},
    {"ESC", "k.a_quit"},
    {"fn+H", "k.a_help"},
    {"ctrl", "k.a_keys"},
    {"ctrl+9|0", "k.a_patch"},
    {"ctrl+DEL", "k.panic"},
    {"ctrl+N|M", "k.a_oct"},
    {"ctrl+V|B", "k.a_trn"},
    {"ctrl+ENTER", "k.tap"},
    {"ctrl+C", "k.a_porta"},
    {"ctrl+Z|X", "k.a_bend"},
    {"ctrl+SPACE", "k.sustain"},
    {"alt+F Z X C", "k.a_pad"},
    {"1|2|3", "k.mute"},
};
constexpr HelpKey kFn[] = {
    {"A", "k.f_mute"},
    {"S|D", "k.f_vol"},
    {"1–7", "k.fx_fn"},
    {"F|Z|X|C", "k.arrows"},
    {"Q", "k.f_rec"},
    {"W", "k.f_undo"},
    {"E", "k.f_play"},
    {"Shift+Q", "k.f_smp"},
    {"T", "k.f_tape", W::TapeHold},
    {"T", "k.f_tape_t", W::TapeToggle},
    {"K", "k.f_scale"},
    {"L", "k.f_chord"},
    {"G|V", "k.f_tilt"},
    {"G", "k.f_centre"},
    {"R|Y", "k.f_assign"},
    {"J", "k.f_shot"},
    {"H", "k.a_help"},
};

constexpr HelpList kLists[] = {
    {"play", kKeys_play, static_cast<int>(sizeof kKeys_play / sizeof(HelpKey))},
    {"keys", kKeys_keys, static_cast<int>(sizeof kKeys_keys / sizeof(HelpKey))},
    {"colpages", kKeys_colpages, static_cast<int>(sizeof kKeys_colpages / sizeof(HelpKey))},
    {"rowpages", kKeys_rowpages, static_cast<int>(sizeof kKeys_rowpages / sizeof(HelpKey))},
    {"patchpages", kKeys_patchpages, static_cast<int>(sizeof kKeys_patchpages / sizeof(HelpKey))},
    {"smppages", kKeys_smppages, static_cast<int>(sizeof kKeys_smppages / sizeof(HelpKey))},
    {"body", kKeys_body, static_cast<int>(sizeof kKeys_body / sizeof(HelpKey))},
    {"op", kKeys_op, static_cast<int>(sizeof kKeys_op / sizeof(HelpKey))},
    {"tapeset", kKeys_tapeset, static_cast<int>(sizeof kKeys_tapeset / sizeof(HelpKey))},
    {"tapelist", kKeys_tapelist, static_cast<int>(sizeof kKeys_tapelist / sizeof(HelpKey))},
    {"tapeauto", kKeys_tapeauto, static_cast<int>(sizeof kKeys_tapeauto / sizeof(HelpKey))},
    {"zones", kKeys_zones, static_cast<int>(sizeof kKeys_zones / sizeof(HelpKey))},
    {"pick", kKeys_pick, static_cast<int>(sizeof kKeys_pick / sizeof(HelpKey))},
    {"vpath", kKeys_vpath, static_cast<int>(sizeof kKeys_vpath / sizeof(HelpKey))},
    {"cvedit", kKeys_cvedit, static_cast<int>(sizeof kKeys_cvedit / sizeof(HelpKey))},
    {"mod", kKeys_mod, static_cast<int>(sizeof kKeys_mod / sizeof(HelpKey))},
    {"matrix", kKeys_matrix, static_cast<int>(sizeof kKeys_matrix / sizeof(HelpKey))},
    {"arp", kKeys_arp, static_cast<int>(sizeof kKeys_arp / sizeof(HelpKey))},
    {"step", kKeys_step, static_cast<int>(sizeof kKeys_step / sizeof(HelpKey))},
    {"perf", kKeys_perf, static_cast<int>(sizeof kKeys_perf / sizeof(HelpKey))},
    {"loop", kKeys_loop, static_cast<int>(sizeof kKeys_loop / sizeof(HelpKey))},
    {"fxpads", kKeys_fxpads, static_cast<int>(sizeof kKeys_fxpads / sizeof(HelpKey))},
    {"fxunit", kKeys_fxunit, static_cast<int>(sizeof kKeys_fxunit / sizeof(HelpKey))},
    {"imgcat", kKeys_imgcat, static_cast<int>(sizeof kKeys_imgcat / sizeof(HelpKey))},
    {"chooser", kKeys_chooser, static_cast<int>(sizeof kKeys_chooser / sizeof(HelpKey))},
    {"presets", kKeys_presets, static_cast<int>(sizeof kKeys_presets / sizeof(HelpKey))},
    {"camera", kKeys_camera, static_cast<int>(sizeof kKeys_camera / sizeof(HelpKey))},
    {"shot", kKeys_shot, static_cast<int>(sizeof kKeys_shot / sizeof(HelpKey))},
    {"imgtabs", kKeys_imgtabs, static_cast<int>(sizeof kKeys_imgtabs / sizeof(HelpKey))},
    {"develop", kKeys_develop, static_cast<int>(sizeof kKeys_develop / sizeof(HelpKey))},
    {"imgcurve", kKeys_imgcurve, static_cast<int>(sizeof kKeys_imgcurve / sizeof(HelpKey))},
    {"files", kKeys_files, static_cast<int>(sizeof kKeys_files / sizeof(HelpKey))},
    {"rec", kKeys_rec, static_cast<int>(sizeof kKeys_rec / sizeof(HelpKey))},
    {"take", kKeys_take, static_cast<int>(sizeof kKeys_take / sizeof(HelpKey))},
    {"smpedit", kKeys_smpedit, static_cast<int>(sizeof kKeys_smpedit / sizeof(HelpKey))},
    {"smpempty", kKeys_smpempty, static_cast<int>(sizeof kKeys_smpempty / sizeof(HelpKey))},
    {"table", kKeys_table, static_cast<int>(sizeof kKeys_table / sizeof(HelpKey))},
    {"missing", kKeys_missing, static_cast<int>(sizeof kKeys_missing / sizeof(HelpKey))},
    {"list", kKeys_list, static_cast<int>(sizeof kKeys_list / sizeof(HelpKey))},
    {"cats", kKeys_cats, static_cast<int>(sizeof kKeys_cats / sizeof(HelpKey))},
    {"chips", kKeys_chips, static_cast<int>(sizeof kKeys_chips / sizeof(HelpKey))},
    {"menu", kKeys_menu, static_cast<int>(sizeof kKeys_menu / sizeof(HelpKey))},
    {"save", kKeys_save, static_cast<int>(sizeof kKeys_save / sizeof(HelpKey))},
    {"card", kKeys_card, static_cast<int>(sizeof kKeys_card / sizeof(HelpKey))},
    {"waves", kKeys_waves, static_cast<int>(sizeof kKeys_waves / sizeof(HelpKey))},
    {"waverow", kKeys_waverow, static_cast<int>(sizeof kKeys_waverow / sizeof(HelpKey))},
    {"midi", kKeys_midi, static_cast<int>(sizeof kKeys_midi / sizeof(HelpKey))},
    {"set", kKeys_set, static_cast<int>(sizeof kKeys_set / sizeof(HelpKey))},
    {"setpad", kKeys_setpad, static_cast<int>(sizeof kKeys_setpad / sizeof(HelpKey))},
    {"language", kKeys_language, static_cast<int>(sizeof kKeys_language / sizeof(HelpKey))},
    {"info", kKeys_info, static_cast<int>(sizeof kKeys_info / sizeof(HelpKey))},
    {"license", kKeys_license, static_cast<int>(sizeof kKeys_license / sizeof(HelpKey))},
    {"reset", kKeys_reset, static_cast<int>(sizeof kKeys_reset / sizeof(HelpKey))},
    {"web", kKeys_web, static_cast<int>(sizeof kKeys_web / sizeof(HelpKey))},
    {"patchpick", kKeys_patchpick, static_cast<int>(sizeof kKeys_patchpick / sizeof(HelpKey))},
};

// --- The soft keys, by their labels. Which are shown, and where, the screens say ------

constexpr HelpSoft kSoft_play[] = {
    {"SCOPE", "s.play.view"},
    {"STEREO", "s.play.view2"},
    {"SPECT", "s.play.view2"},
    {"SGRAM", "s.play.view2"},
    {"ARP", "s.play.arp"},
    {"LATCH", "s.play.latch"},
    {"HOLD", "s.play.hold"},
    {"GLITCH", "s.play.glitch", W::GlitchHold},
    {"GLITCH", "s.play.glitch_t", W::GlitchToggle},
};
constexpr HelpSoft kSoft_va[] = {
    {"CONFIG", "s.va.config"},
    {"MAIN", "s.va.main"},
    {"MOD", "s.va.mod"},
    {"UNISON", "s.va.unison"},
    {"SYNC", "s.va.sync"},
};
constexpr HelpSoft kSoft_wt[] = {
    {"TABLE", "s.wt.table"},
    {"POS", "s.wt.pos"},
    {"IMAGE", "s.wt.image"},
    {"AMT", "s.wt.amt"},
    {"MOD", "s.wt.mod"},
};
constexpr HelpSoft kSoft_add[] = {
    {"SPEC A", "s.add.a"},
    {"SPEC B", "s.add.b"},
    {"MORPH", "s.add.morph"},
    {"TILT", "s.add.tilt"},
    {"STRETCH", "s.add.stretch"},
};
constexpr HelpSoft kSoft_gran[] = {
    {"SOURCE", "s.gran.source"},
    {"POS", "s.gran.pos"},
    {"GRAIN", "s.gran.grain"},
    {"PITCH", "s.gran.pitch"},
    {"FREEZE", "s.gran.freeze"},
};
constexpr HelpSoft kSoft_samp[] = {
    {"ZONES", "s.samp.zones"},
    {"LOOP", "s.samp.loop"},
    {"START", "s.samp.start"},
    {"END", "s.samp.end"},
    {"ROOT", "s.samp.root"},
};
constexpr HelpSoft kSoft_zones[] = {
    {"ADD", "s.zones.add"},
    {"DEL", "s.zones.del"},
    {"FILE", "s.zones.file"},
    {"SPLIT", "s.zones.split"},
    {"PITCH", "s.zones.pitch"},
};
constexpr HelpSoft kSoft_tape[] = {
    {"TAPESET", "s.tape.set"},
    {"AGE", "s.tape.age"},
    {"WOW/FLT", "s.tape.wow"},
    {"TONE", "s.tape.tone"},
    {"RELEASE", "s.tape.release"},
};
constexpr HelpSoft kSoft_tapeset[] = {
    {"EDIT", "s.tapeset.edit"},
    {"NEW", "s.tapeset.new"},
    {"MOVE", "s.tapeset.move"},
    {"CLEAR", "s.tapeset.clear"},
    {"DEL", "s.tapeset.del"},
    {"LOAD", "s.tapeset.load"},
};
constexpr HelpSoft kSoft_tapelist[] = {
    {"ADD", "s.tapelist.add"},
    {"DEL", "s.tapelist.del"},
    {"MOVE", "s.tapelist.move"},
    {"AUTO", "s.tapelist.auto"},
    {"SAVE", "s.tapelist.save"},
};
constexpr HelpSoft kSoft_img[] = {
    {"IMAGE", "s.img.image"},
    {"ROWS", "s.img.rows"},
    {"MAP", "s.img.map"},
    {"TIME", "s.img.time"},
    {"CURVE", "s.img.curve"},
};
constexpr HelpSoft kSoft_west[] = {
    {"FOLD", "s.west.fold"},
    {"SYM", "s.west.sym"},
    {"FM", "s.west.fm"},
    {"LPG", "s.west.lpg"},
    {"STRIKE", "s.west.strike"},
};
constexpr HelpSoft kSoft_modal[] = {
    {"MATERIAL", "s.modal.material"},
    {"EXCITER", "s.modal.exciter"},
    {"POSITION", "s.modal.position"},
    {"BRIGHT", "s.modal.bright"},
    {"DECAY", "s.modal.decay"},
};
constexpr HelpSoft kSoft_vocoder[] = {
    {"SOURCE", "s.vocoder.source"},
    {"BANDS", "s.vocoder.bands"},
    {"FORMANT", "s.vocoder.formant"},
    {"WAVE", "s.vocoder.wave"},
    {"FREEZE", "s.vocoder.freeze"},
};
constexpr HelpSoft kSoft_grand[] = {
    {"BRIGHT", "s.grand.bright"},
    {"HAMMER", "s.grand.hammer"},
    {"DECAY", "s.grand.decay"},
    {"BODY", "s.grand.body"},
    {"MOTION", "s.grand.motion"},
};
constexpr HelpSoft kSoft_voice[] = {
    {"LYRICS", "s.voice.lyrics"},
    {"VOWEL", "s.voice.vowel"},
    {"SHIFT", "s.voice.shift"},
    {"BREATH", "s.voice.breath"},
    {"RESET", "s.voice.reset"},
};
constexpr HelpSoft kSoft_fm[] = {
    {"ALGO", "s.fm.algo"},
    {"◀ OP", "s.fm.prev"},
    {"OP ▶", "s.fm.next"},
    {"WAVE", "s.fm.wave"},
    {"ENV", "s.fm.env"},
    {"LIST", "s.fm.list"},
};
constexpr HelpSoft kSoft_vector[] = {
    {"CORNER", "s.vector.corner"},
    {"WAVE", "s.vector.wave"},
    {"TUNE", "s.vector.tune"},
    {"PATH", "s.vector.path"},
    {"LOOP", "s.vector.loop"},
};
constexpr HelpSoft kSoft_vpath[] = {
    {"◀ PT", "s.vpath.prev"},
    {"PT ▶", "s.vpath.next"},
    {"+ PT", "s.vpath.add"},
    {"− PT", "s.vpath.del"},
    {"LOOP", "s.vector.loop"},
};
constexpr HelpSoft kSoft_off[] = {
    {"FROM A", "s.off.from_a"},
    {"FROM B", "s.off.from_b"},
    {"FROM C", "s.off.from_c"},
    {"RANDOM", "s.off.random"},
};
constexpr HelpSoft kSoft_pick[] = {
    {"FOLDER", "s.pick.folder"},
    {"UP", "s.pick.up"},
    {"REC", "s.pick.rec"},
    {"SELECT", "s.pick.select"},
};
constexpr HelpSoft kSoft_slot[] = {
    {"TYPE", "s.slot.type"},
    {"SWAP", "s.slot.swap"},
};
constexpr HelpSoft kSoft_filter[] = {
    {"CUTOFF", "s.filter.cutoff"},
    {"RESO", "s.filter.reso"},
    {"ENV", "s.filter.env"},
};
constexpr HelpSoft kSoft_comb[] = {
    {"FREQ", "s.comb.freq"},
    {"FB", "s.comb.fb"},
    {"DAMP", "s.comb.damp"},
};
constexpr HelpSoft kSoft_formant[] = {
    {"VOWEL", "s.formant.vowel"},
    {"SHIFT", "s.formant.shift"},
    {"RESO", "s.formant.reso"},
};
constexpr HelpSoft kSoft_ring[] = {
    {"WAVE", "s.ring.wave"},
    {"RATIO", "s.ring.ratio"},
    {"MIX", "s.ring.mix"},
};
constexpr HelpSoft kSoft_shaper[] = {
    {"CURVE", "s.shaper.curve"},
    {"DRIVE", "s.shaper.drive"},
    {"BIAS", "s.shaper.bias"},
};
constexpr HelpSoft kSoft_imgflt[] = {
    {"IMAGE", "s.imgflt.image"},
    {"BANDS", "s.imgflt.bands"},
    {"TIME", "s.imgflt.time"},
};
constexpr HelpSoft kSoft_curve[] = {
    {"SOURCE", "s.curve.source"},
    {"EDIT", "s.curve.edit"},
    {"DEPTH", "s.curve.depth"},
};
constexpr HelpSoft kSoft_cvedit[] = {
    {"+ PT", "s.cvedit.add"},
    {"− PT", "s.cvedit.del"},
    {"FLAT", "s.cvedit.flat"},
    {"ESC", "s.cvedit.esc"},
};
constexpr HelpSoft kSoft_amp[] = {
    {"LEVEL", "s.amp.level"},
    {"PAN", "s.amp.pan"},
    {"SPLIT", "s.amp.split"},
    {"ADSR", "s.amp.adsr"},
    {"ENV", "s.amp.env"},
};
constexpr HelpSoft kSoft_env[] = {
    {"TEMPL", "s.env.templ"},
    {"◀ PT", "s.vpath.prev"},
    {"PT ▶", "s.vpath.next"},
    {"+ PT", "s.env.add"},
    {"− PT", "s.env.del"},
};
constexpr HelpSoft kSoft_lfo[] = {
    {"WAVE", "s.lfo.wave"},
    {"RATE", "s.lfo.rate"},
    {"SYNC", "s.lfo.sync"},
    {"PHASE", "s.lfo.phase"},
    {"FADE", "s.lfo.fade"},
};
constexpr HelpSoft kSoft_matrix[] = {
    {"SRC", "s.matrix.src"},
    {"DEST", "s.matrix.dest"},
    {"AMT", "s.matrix.amt"},
    {"VIA", "s.matrix.via"},
    {"CLEAR", "s.matrix.clear"},
};
constexpr HelpSoft kSoft_arp[] = {
    {"PATTERN", "s.arp.pattern"},
    {"RATE", "s.arp.rate"},
    {"OCT", "s.arp.oct"},
    {"GATE", "s.arp.gate"},
    {"LATCH", "s.arp.latch"},
};
constexpr HelpSoft kSoft_step[] = {
    {"◀ ST", "s.step.prev"},
    {"ST ▶", "s.step.next"},
    {"ON/OFF", "s.step.onoff"},
    {"RAND", "s.step.rand"},
    {"CLEAR", "s.step.clear"},
};
constexpr HelpSoft kSoft_glitch[] = {
    {"TYPE", "s.glitch.type"},
    {"AMOUNT", "s.glitch.amount"},
    {"CHAOS", "s.glitch.chaos"},
    {"POS", "s.glitch.pos"},
    {"GLITCH", "s.glitch.on"},
};
constexpr HelpSoft kSoft_key[] = {
    {"LOCK", "s.key.lock"},
    {"ROOT", "s.key.root"},
    {"SCALE", "s.key.scale"},
    {"CHORD", "s.key.chord"},
    {"LEARN", "s.key.learn"},
};
constexpr HelpSoft kSoft_tapestop[] = {
    {"MODE", "s.tapestop.mode"},
    {"STOP", "s.tapestop.stop"},
    {"START", "s.tapestop.start"},
    {"CURVE", "s.tapestop.curve"},
    {"TAPE", "s.tapestop.tape", W::TapeHold},
    {"TAPE", "s.tapestop.tape_t", W::TapeToggle},
};
constexpr HelpSoft kSoft_loop[] = {
    {"REC", "s.loop.rec"},
    {"DUB", "s.loop.dub"},
    {"STOP", "s.loop.stop"},
    {"PLAY", "s.loop.play"},
    {"UNDO", "s.loop.undo"},
    {"CLEAR", "s.loop.clear"},
    {"SAVE", "s.loop.save"},
};
constexpr HelpSoft kSoft_fxpads[] = {
    {"BYPASS", "s.fxpads.bypass"},
    {"EDIT", "s.fxpads.edit"},
    {"DRY", "s.fxpads.dry"},
};
constexpr HelpSoft kSoft_fxmix[] = {
    {"MIX", "s.fxmix.mix"},
    {"BYPASS", "s.fxpads.bypass"},
};
constexpr HelpSoft kSoft_drive[] = {
    {"DRIVE", "s.drive.drive"},
    {"TONE", "s.drive.tone"},
};
constexpr HelpSoft kSoft_crush[] = {
    {"BITS", "s.crush.bits"},
    {"DOWN", "s.crush.down"},
};
constexpr HelpSoft kSoft_chorus[] = {
    {"RATE", "s.chorus.rate"},
    {"DEPTH", "s.chorus.depth"},
};
constexpr HelpSoft kSoft_fxtape[] = {
    {"WOW", "s.fxtape.wow"},
    {"FLUTTER", "s.fxtape.flutter"},
    {"AGE", "s.tape.age"},
};
constexpr HelpSoft kSoft_fxcomb[] = {
    {"FREQ", "s.fxcomb.freq"},
    {"FDBK", "s.fxcomb.fdbk"},
};
constexpr HelpSoft kSoft_delay[] = {
    {"TIME", "s.delay.time"},
    {"FDBK", "s.delay.fdbk"},
    {"TONE", "s.delay.tone"},
};
constexpr HelpSoft kSoft_reverb[] = {
    {"SIZE", "s.reverb.size"},
    {"WIDTH", "s.reverb.width"},
};
constexpr HelpSoft kSoft_limiter[] = {
    {"RESET", "s.limiter.reset"},
};
constexpr HelpSoft kSoft_imgcat[] = {
    {"CAMERA", "s.imgcat.camera"},
    {"FILE", "s.imgcat.file"},
    {"COPY", "s.imgcat.copy"},
    {"DEVELOP", "s.imgcat.develop"},
    {"CLEAR", "s.imgcat.clear"},
};
constexpr HelpSoft kSoft_camera[] = {
    {"SHOOT", "s.camera.shoot"},
    {"TIMER", "s.camera.timer"},
    {"TIMER 3s", "s.camera.timer"},
};
constexpr HelpSoft kSoft_shot[] = {
    {"USE", "s.shot.use"},
    {"DEVELOP", "s.shot.develop"},
    {"RETAKE", "s.shot.retake"},
};
constexpr HelpSoft kSoft_develop[] = {
    {"◀ PANEL", "s.develop.prev"},
    {"PANEL ▶", "s.develop.next"},
    {"BEFORE", "s.develop.before"},
    {"PRESET", "s.develop.preset"},
    {"RESET", "s.develop.reset"},
};
constexpr HelpSoft kSoft_imgcurve[] = {
    {"◀ PT", "s.vpath.prev"},
    {"PT ▶", "s.vpath.next"},
    {"+ PT", "s.env.add"},
    {"− PT", "s.env.del"},
};
constexpr HelpSoft kSoft_files[] = {
    {"FOLDER", "s.files.folder"},
    {"SORT", "s.files.sort"},
    {"NAME", "s.files.name"},
    {"DEL", "s.files.del"},
    {"EDIT", "s.files.edit"},
};
constexpr HelpSoft kSoft_rec[] = {
    {"REC", "s.rec.rec"},
    {"STOP", "s.rec.stop"},
    {"SOURCE", "s.rec.source"},
    {"START", "s.rec.start"},
    {"THRESH", "s.rec.thresh"},
    {"BARS", "s.rec.bars"},
};
constexpr HelpSoft kSoft_take[] = {
    {"SAVE", "s.take.save"},
    {"EDIT", "s.take.edit"},
    {"DISCARD", "s.take.discard"},
    {"NAME", "s.take.name"},
    {"LISTEN", "s.take.listen"},
};
constexpr HelpSoft kSoft_smpedit[] = {
    {"S / E", "s.smpedit.se"},
    {"S", "s.smpedit.s"},
    {"E", "s.smpedit.e"},
    {"ZOOM", "s.smpedit.zoom"},
    {"LISTEN", "s.smpedit.listen"},
    {"APPLY", "s.smpedit.apply"},
    {"SAVE", "s.smpedit.save"},
    {"CANCEL", "s.smpedit.cancel"},
};
constexpr HelpSoft kSoft_table[] = {
    {"FRAMES", "s.table.frames"},
    {"PITCH", "s.table.pitch"},
    {"LISTEN", "s.table.listen"},
    {"SAVE", "s.table.save"},
    {"1 WAVE", "s.table.one"},
};
constexpr HelpSoft kSoft_missing[] = {
    {"FIND", "s.missing.find"},
    {"FIX", "s.missing.fix"},
    {"ALL", "s.missing.all"},
};
constexpr HelpSoft kSoft_list[] = {
    {"FILTER", "s.list.filter"},
    {"SORT", "s.files.sort"},
    {"★ FAV", "s.list.fav"},
    {"MENU", "s.list.menu"},
    {"LOAD", "s.list.load"},
};
constexpr HelpSoft kSoft_save[] = {
    {"SAVE", "s.save.save"},
    {"SAVE AS", "s.save.as"},
    {"CATEGORY", "s.save.category"},
    {"TAG", "s.save.tag"},
    {"NAME", "s.save.name"},
};
constexpr HelpSoft kSoft_card[] = {
    {"EXPORT", "s.card.export"},
    {"IMPORT", "s.card.import"},
};
constexpr HelpSoft kSoft_waves[] = {
    {"WAV", "s.waves.wav"},
    {"IMAGE", "s.waves.image"},
    {"BUILT-IN", "s.waves.builtin"},
    {"CLEAR", "s.waves.clear"},
};
constexpr HelpSoft kSoft_midi[] = {
    {"LEARN", "s.midi.learn"},
    {"CLEAR", "s.midi.clear"},
    {"PORT", "s.midi.port"},
    {"OUT", "s.midi.out"},
    {"BLE", "s.midi.ble"},
};
constexpr HelpSoft kSoft_info[] = {
    {"LICENSE", "s.info.license"},
    {"WEB", "s.info.web"},
    {"RESET", "s.info.reset"},
};
constexpr HelpSoft kSoft_web[] = {
    {"ON/OFF", "s.web.onoff"},
    {"NEW PIN", "s.web.pin"},
    {"REVOKE", "s.web.revoke"},
    {"BACK", "s.web.back"},
};

constexpr HelpGroup kGroups[] = {
    {"play", kSoft_play, static_cast<int>(sizeof kSoft_play / sizeof(HelpSoft))},
    {"va", kSoft_va, static_cast<int>(sizeof kSoft_va / sizeof(HelpSoft))},
    {"wt", kSoft_wt, static_cast<int>(sizeof kSoft_wt / sizeof(HelpSoft))},
    {"add", kSoft_add, static_cast<int>(sizeof kSoft_add / sizeof(HelpSoft))},
    {"gran", kSoft_gran, static_cast<int>(sizeof kSoft_gran / sizeof(HelpSoft))},
    {"samp", kSoft_samp, static_cast<int>(sizeof kSoft_samp / sizeof(HelpSoft))},
    {"zones", kSoft_zones, static_cast<int>(sizeof kSoft_zones / sizeof(HelpSoft))},
    {"tape", kSoft_tape, static_cast<int>(sizeof kSoft_tape / sizeof(HelpSoft))},
    {"tapeset", kSoft_tapeset, static_cast<int>(sizeof kSoft_tapeset / sizeof(HelpSoft))},
    {"tapelist", kSoft_tapelist, static_cast<int>(sizeof kSoft_tapelist / sizeof(HelpSoft))},
    {"img", kSoft_img, static_cast<int>(sizeof kSoft_img / sizeof(HelpSoft))},
    {"west", kSoft_west, static_cast<int>(sizeof kSoft_west / sizeof(HelpSoft))},
    {"modal", kSoft_modal, static_cast<int>(sizeof kSoft_modal / sizeof(HelpSoft))},
    {"vocoder", kSoft_vocoder, static_cast<int>(sizeof kSoft_vocoder / sizeof(HelpSoft))},
    {"grand", kSoft_grand, static_cast<int>(sizeof kSoft_grand / sizeof(HelpSoft))},
    {"voice", kSoft_voice, static_cast<int>(sizeof kSoft_voice / sizeof(HelpSoft))},
    {"fm", kSoft_fm, static_cast<int>(sizeof kSoft_fm / sizeof(HelpSoft))},
    {"vector", kSoft_vector, static_cast<int>(sizeof kSoft_vector / sizeof(HelpSoft))},
    {"vpath", kSoft_vpath, static_cast<int>(sizeof kSoft_vpath / sizeof(HelpSoft))},
    {"off", kSoft_off, static_cast<int>(sizeof kSoft_off / sizeof(HelpSoft))},
    {"pick", kSoft_pick, static_cast<int>(sizeof kSoft_pick / sizeof(HelpSoft))},
    {"slot", kSoft_slot, static_cast<int>(sizeof kSoft_slot / sizeof(HelpSoft))},
    {"filter", kSoft_filter, static_cast<int>(sizeof kSoft_filter / sizeof(HelpSoft))},
    {"comb", kSoft_comb, static_cast<int>(sizeof kSoft_comb / sizeof(HelpSoft))},
    {"formant", kSoft_formant, static_cast<int>(sizeof kSoft_formant / sizeof(HelpSoft))},
    {"ring", kSoft_ring, static_cast<int>(sizeof kSoft_ring / sizeof(HelpSoft))},
    {"shaper", kSoft_shaper, static_cast<int>(sizeof kSoft_shaper / sizeof(HelpSoft))},
    {"imgflt", kSoft_imgflt, static_cast<int>(sizeof kSoft_imgflt / sizeof(HelpSoft))},
    {"curve", kSoft_curve, static_cast<int>(sizeof kSoft_curve / sizeof(HelpSoft))},
    {"cvedit", kSoft_cvedit, static_cast<int>(sizeof kSoft_cvedit / sizeof(HelpSoft))},
    {"amp", kSoft_amp, static_cast<int>(sizeof kSoft_amp / sizeof(HelpSoft))},
    {"env", kSoft_env, static_cast<int>(sizeof kSoft_env / sizeof(HelpSoft))},
    {"lfo", kSoft_lfo, static_cast<int>(sizeof kSoft_lfo / sizeof(HelpSoft))},
    {"matrix", kSoft_matrix, static_cast<int>(sizeof kSoft_matrix / sizeof(HelpSoft))},
    {"arp", kSoft_arp, static_cast<int>(sizeof kSoft_arp / sizeof(HelpSoft))},
    {"step", kSoft_step, static_cast<int>(sizeof kSoft_step / sizeof(HelpSoft))},
    {"glitch", kSoft_glitch, static_cast<int>(sizeof kSoft_glitch / sizeof(HelpSoft))},
    {"key", kSoft_key, static_cast<int>(sizeof kSoft_key / sizeof(HelpSoft))},
    {"tapestop", kSoft_tapestop, static_cast<int>(sizeof kSoft_tapestop / sizeof(HelpSoft))},
    {"loop", kSoft_loop, static_cast<int>(sizeof kSoft_loop / sizeof(HelpSoft))},
    {"fxpads", kSoft_fxpads, static_cast<int>(sizeof kSoft_fxpads / sizeof(HelpSoft))},
    {"fxmix", kSoft_fxmix, static_cast<int>(sizeof kSoft_fxmix / sizeof(HelpSoft))},
    {"drive", kSoft_drive, static_cast<int>(sizeof kSoft_drive / sizeof(HelpSoft))},
    {"crush", kSoft_crush, static_cast<int>(sizeof kSoft_crush / sizeof(HelpSoft))},
    {"chorus", kSoft_chorus, static_cast<int>(sizeof kSoft_chorus / sizeof(HelpSoft))},
    {"fxtape", kSoft_fxtape, static_cast<int>(sizeof kSoft_fxtape / sizeof(HelpSoft))},
    {"fxcomb", kSoft_fxcomb, static_cast<int>(sizeof kSoft_fxcomb / sizeof(HelpSoft))},
    {"delay", kSoft_delay, static_cast<int>(sizeof kSoft_delay / sizeof(HelpSoft))},
    {"reverb", kSoft_reverb, static_cast<int>(sizeof kSoft_reverb / sizeof(HelpSoft))},
    {"limiter", kSoft_limiter, static_cast<int>(sizeof kSoft_limiter / sizeof(HelpSoft))},
    {"imgcat", kSoft_imgcat, static_cast<int>(sizeof kSoft_imgcat / sizeof(HelpSoft))},
    {"camera", kSoft_camera, static_cast<int>(sizeof kSoft_camera / sizeof(HelpSoft))},
    {"shot", kSoft_shot, static_cast<int>(sizeof kSoft_shot / sizeof(HelpSoft))},
    {"develop", kSoft_develop, static_cast<int>(sizeof kSoft_develop / sizeof(HelpSoft))},
    {"imgcurve", kSoft_imgcurve, static_cast<int>(sizeof kSoft_imgcurve / sizeof(HelpSoft))},
    {"files", kSoft_files, static_cast<int>(sizeof kSoft_files / sizeof(HelpSoft))},
    {"rec", kSoft_rec, static_cast<int>(sizeof kSoft_rec / sizeof(HelpSoft))},
    {"take", kSoft_take, static_cast<int>(sizeof kSoft_take / sizeof(HelpSoft))},
    {"smpedit", kSoft_smpedit, static_cast<int>(sizeof kSoft_smpedit / sizeof(HelpSoft))},
    {"table", kSoft_table, static_cast<int>(sizeof kSoft_table / sizeof(HelpSoft))},
    {"missing", kSoft_missing, static_cast<int>(sizeof kSoft_missing / sizeof(HelpSoft))},
    {"list", kSoft_list, static_cast<int>(sizeof kSoft_list / sizeof(HelpSoft))},
    {"save", kSoft_save, static_cast<int>(sizeof kSoft_save / sizeof(HelpSoft))},
    {"card", kSoft_card, static_cast<int>(sizeof kSoft_card / sizeof(HelpSoft))},
    {"waves", kSoft_waves, static_cast<int>(sizeof kSoft_waves / sizeof(HelpSoft))},
    {"midi", kSoft_midi, static_cast<int>(sizeof kSoft_midi / sizeof(HelpSoft))},
    {"info", kSoft_info, static_cast<int>(sizeof kSoft_info / sizeof(HelpSoft))},
    {"web", kSoft_web, static_cast<int>(sizeof kSoft_web / sizeof(HelpSoft))},
};

// --- The scenes -----------------------------------------------------------------------
// id, title ("{0}": the channel, "{1}": the slot), keys, keys while the page column / row is chosen,
// soft keys (one or two groups), note (a page of its own)

constexpr HelpScene kScenes[] = {
    {"play", "PLAY", "play", "play", "play", ""},
    {"src.va", "{0} › SOURCE › VA", "body", "colpages", "va", ""},
    {"src.fm", "{0} › SOURCE › FM", "body", "colpages", "fm", ""},
    {"src.wt", "{0} › SOURCE › WT", "body", "colpages", "wt", ""},
    {"src.add", "{0} › SOURCE › ADD", "body", "colpages", "add", ""},
    {"src.vector", "{0} › SOURCE › VECTOR", "body", "colpages", "vector", ""},
    {"src.west", "{0} › SOURCE › WEST", "body", "colpages", "west", ""},
    {"src.modal", "{0} › SOURCE › MODAL", "body", "colpages", "modal", ""},
    {"src.grand", "{0} › SOURCE › GRAND", "body", "colpages", "grand", "grand"},
    {"src.voice", "{0} › SOURCE › VOICE", "body", "colpages", "voice", "voice"},
    {"src.vocoder", "{0} › SOURCE › VOCODER", "body", "colpages", "vocoder", "vocoder_mic"},
    {"src.samp", "{0} › SOURCE › SAMP", "body", "colpages", "samp", ""},
    {"src.tape", "{0} › SOURCE › TAPE", "body", "colpages", "tape", ""},
    {"src.gran", "{0} › SOURCE › GRAN", "body", "colpages", "gran", "gran_mic"},
    {"src.img", "{0} › SOURCE › IMG", "body", "colpages", "img", ""},
    {"src.off", "{0} › SOURCE › OFF", "body", "colpages", "off", ""},
    {"src.fmop", "{0} › FM › OP", "op", "colpages", "fm", ""},
    {"src.vpath", "{0} › VECTOR › PATH", "vpath", "colpages", "vpath", ""},
    {"src.zones", "{0} › SAMP › ZONES", "zones", "colpages", "zones", ""},
    {"src.tapeset", "{0} › TAPE › TAPESET", "tapeset", "tapeset", "tapeset", ""},
    {"src.tapelist", "{0} › TAPE › EDIT", "tapelist", "colpages", "tapelist", ""},
    {"src.tapeauto", "{0} › TAPE › AUTO", "tapeauto", "tapeauto", "", ""},
    {"pick", "{0} › FILE", "pick", "pick", "pick", ""},
    {"slot.off", "{0} › SLOT {1} › OFF", "body", "colpages", "slot", ""},
    {"slot.filter", "{0} › SLOT {1} › FILTER", "body", "colpages", "slot filter", ""},
    {"slot.comb", "{0} › SLOT {1} › COMB", "body", "colpages", "slot comb", ""},
    {"slot.formant", "{0} › SLOT {1} › FORMANT", "body", "colpages", "slot formant", ""},
    {"slot.ring", "{0} › SLOT {1} › RING", "body", "colpages", "slot ring", ""},
    {"slot.shaper", "{0} › SLOT {1} › SHAPER", "body", "colpages", "slot shaper", ""},
    {"slot.imgflt", "{0} › SLOT {1} › IMG FLT", "body", "colpages", "slot imgflt", ""},
    {"slot.curve", "{0} › SLOT {1} › CURVE", "body", "colpages", "slot curve", ""},
    {"slot.curveedit", "{0} › SLOT {1} › CURVE", "cvedit", "colpages", "cvedit", ""},
    {"amp", "{0} › AMP", "body", "colpages", "amp", "patch_voices"},
    {"mod.env", "MOD › ENV", "mod", "rowpages", "env", ""},
    {"mod.lfo", "MOD › LFO", "mod", "rowpages", "lfo", ""},
    {"mod.matrix", "MOD › MATRIX", "matrix", "rowpages", "matrix", ""},
    {"perf.arp", "PERF › ARP", "arp", "rowpages", "arp", ""},
    {"perf.step", "PERF › STEP", "step", "rowpages", "step", "step"},
    {"perf.glitch", "PERF › GLITCH", "perf", "rowpages", "glitch", ""},
    {"perf.key", "PERF › KEY", "perf", "rowpages", "key", ""},
    {"perf.tape", "PERF › TAPE", "perf", "rowpages", "tapestop", ""},
    {"perf.loop", "PERF › LOOP", "loop", "rowpages", "loop", "loop"},
    {"fx.list", "FX", "fxpads", "fxpads", "fxpads", ""},
    {"fx.drive", "FX › DRIVE", "fxunit", "fxunit", "drive fxmix", ""},
    {"fx.crush", "FX › CRUSH", "fxunit", "fxunit", "crush fxmix", ""},
    {"fx.chorus", "FX › CHORUS", "fxunit", "fxunit", "chorus fxmix", ""},
    {"fx.tape", "FX › TAPE", "fxunit", "fxunit", "fxtape fxmix", ""},
    {"fx.comb", "FX › MULTICOMB", "fxunit", "fxunit", "fxcomb fxmix", ""},
    {"fx.delay", "FX › DELAY", "fxunit", "fxunit", "delay fxmix", ""},
    {"fx.reverb", "FX › REVERB", "fxunit", "fxunit", "reverb fxmix", ""},
    {"fx.limiter", "FX › LIMITER", "fxunit", "fxunit", "limiter", ""},
    {"img.list", "IMG", "imgcat", "imgcat", "imgcat", ""},
    {"img.files", "IMG › FILE", "chooser", "chooser", "", ""},
    {"img.camera", "IMG › CAMERA", "camera", "camera", "camera", ""},
    {"img.shot", "IMG › CAMERA", "shot", "shot", "shot", ""},
    {"img.develop", "IMG › DEVELOP", "develop", "imgtabs", "develop", ""},
    {"img.curve", "IMG › DEVELOP", "imgcurve", "imgtabs", "imgcurve", ""},
    {"img.presets", "IMG › PRESET", "presets", "presets", "", ""},
    {"smp.files", "SMP › FILES", "files", "smppages", "files", ""},
    {"smp.rec", "SMP › REC", "rec", "smppages", "rec", "rec"},
    {"smp.take", "SMP › REC", "take", "smppages", "take", ""},
    {"smp.edit", "SMP › EDIT", "smpedit", "smppages", "smpedit", ""},
    {"smp.empty", "SMP", "smpempty", "smppages", "", ""},
    {"smp.table", "SMP › TABLE", "table", "smppages", "table", ""},
    {"smp.missing", "SMP › MISSING", "missing", "smppages", "missing", ""},
    {"patch.list", "PATCH › LIST", "list", "patchpages", "list", ""},
    {"patch.cats", "PATCH › LIST", "cats", "cats", "list", ""},
    {"patch.filter", "PATCH › FILTER", "chips", "chips", "list", ""},
    {"patch.menu", "PATCH › MENU", "menu", "menu", "", ""},
    {"patch.save", "PATCH › SAVE", "save", "patchpages", "save", ""},
    {"patch.card", "PATCH › CARD", "card", "patchpages", "card", ""},
    {"patch.waves", "PATCH › WAVES", "waves", "patchpages", "waves", ""},
    {"patch.waverow", "PATCH › WAVES", "waverow", "waverow", "waves", ""},
    {"patch.files", "PATCH › FILE", "chooser", "chooser", "", ""},
    {"set.midi", "SET › MIDI", "midi", "colpages", "midi", ""},
    {"set.midiout", "SET › MIDI OUT", "set", "colpages", "midi", ""},
    {"set.ble", "SET › BLE", "set", "colpages", "midi", ""},
    {"set.keyboard", "SET › KEYBOARD", "set", "colpages", "", ""},
    {"set.pad", "SET › IMU/PAD", "setpad", "colpages", "", ""},
    {"set.audio", "SET › AUDIO", "set", "colpages", "", ""},
    {"set.language", "SET › LANGUAGE", "language", "colpages", "", ""},
    {"set.display", "SET › DISPLAY", "set", "colpages", "", ""},
    {"set.camera", "SET › CAMERA", "set", "colpages", "", ""},
    {"set.info", "SET › INFO", "info", "colpages", "info", ""},
    {"set.license", "SET › LICENSE", "license", "license", "info", ""},
    {"set.reset", "SET › RESET", "reset", "reset", "info", ""},
    {"set.web", "SET › WEB", "web", "web", "web", ""},
    {"set.patch", "SET › LOAD PATCH", "patchpick", "patchpick", "", ""},
};

}  // namespace

const HelpScene* helpScenes(int* count) {
  *count = static_cast<int>(sizeof kScenes / sizeof(HelpScene));
  return kScenes;
}

int helpScene(const char* id) {
  int n = 0;
  const HelpScene* s = helpScenes(&n);
  for (int i = 0; i < n; ++i)
    if (std::strcmp(s[i].id, id) == 0) return i;
  return -1;
}

const HelpList* helpList(const char* id) {
  for (const HelpList& l : kLists)
    if (std::strcmp(l.id, id) == 0) return &l;
  return nullptr;
}

const HelpGroup* helpGroups(int* count) {
  *count = static_cast<int>(sizeof kGroups / sizeof(HelpGroup));
  return kGroups;
}

const HelpGroup* helpGroup(const std::string& id) {
  for (const HelpGroup& g : kGroups)
    if (id == g.id) return &g;
  return nullptr;
}

HelpList helpAny() { return {"any", kAny, static_cast<int>(sizeof kAny / sizeof(HelpKey))}; }
HelpList helpFn() { return {"fn", kFn, static_cast<int>(sizeof kFn / sizeof(HelpKey))}; }

const char* helpSoftText(const HelpScene& s, const std::string& label, bool glitchToggle, bool tapeToggle) {
  const std::string groups = s.softs;
  size_t at = 0;
  while (at < groups.size()) {
    const size_t end = std::min(groups.find(' ', at), groups.size());
    if (const HelpGroup* g = helpGroup(groups.substr(at, end - at)))
      for (int i = 0; i < g->count; ++i)
        if (label == g->softs[i].label && helpHolds(g->softs[i].when, glitchToggle, tapeToggle)) return g->softs[i].text;
    at = end + 1;
  }
  return nullptr;
}

}  // namespace og::ui
