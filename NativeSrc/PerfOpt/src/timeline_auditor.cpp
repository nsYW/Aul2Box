#include "timeline_auditor.hpp"

namespace sopt {

namespace {

bool contains_icase(const std::wstring& hay, const wchar_t* needle) {
    if (!needle || needle[0] == L'\0') return false;
    std::wstring h = hay;
    std::wstring n = needle;
    for (auto& ch : h) ch = static_cast<wchar_t>(towlower(ch));
    for (auto& ch : n) ch = static_cast<wchar_t>(towlower(ch));
    return h.find(n) != std::wstring::npos;
}

bool is_heavy_blur_or_outline_effect(const std::wstring& name) {
    return contains_icase(name, L"ぼかし") ||
           contains_icase(name, L"グロー") ||
           contains_icase(name, L"縁取り") ||
           contains_icase(name, L"ドロップシャドウ") ||
           contains_icase(name, L"放射ブラー") ||
           contains_icase(name, L"方向ブラー") ||
           contains_icase(name, L"レンズブラー") ||
           contains_icase(name, L"シャドー") ||
           contains_icase(name, L"blur") ||
           contains_icase(name, L"glow") ||
           contains_icase(name, L"shadow") ||
           contains_icase(name, L"outline");
}

bool is_known_readback_or_legacy_script(const std::wstring& name) {
    return contains_icase(name, L"imageloader") ||
           contains_icase(name, L"modulator") ||
           contains_icase(name, L"rikky_blend") ||
           contains_icase(name, L"pixelsorter") ||
           contains_icase(name, L"getpixeldata") ||
           contains_icase(name, L"モザイク") ||
           contains_icase(name, L"ラスター");
}

struct AuditContext {
    EDIT_INFO   info{};
    AuditReport report{};
};

void audit_read_callback(void* param, EDIT_SECTION* edit) {
    try {
        if (!param || !edit || !edit->find_object || !edit->get_object_layer_frame) return;
        const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
        auto* ctx = static_cast<AuditContext*>(param);
        AuditReport& rep = ctx->report;

        const int max_layer = clamp_i(ctx->info.layer_max, 0, 128);
        const int cur_frame = ctx->info.frame;
        constexpr int kMaxObjects = 2048;

        int total_objs = 0;
        int active_at_cursor = 0;
        std::vector<EFFECT_HANDLE> effs;

        for (int layer = 0; layer <= max_layer && total_objs < kMaxObjects; ++layer) {
            ++rep.layers_scanned;
            const bool layer_enabled = (ver >= kVerScriptModuleName && edit->get_layer_enable)
                ? edit->get_layer_enable(layer) : true;

            int search_frame = 0;
            int guard_iter   = 0;
            while (guard_iter++ < 512 && total_objs < kMaxObjects) {
                OBJECT_HANDLE obj = edit->find_object(layer, search_frame);
                if (!obj) break;

                OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(obj);
                if (lf.end < search_frame) break;
                search_frame = lf.end + 1;
                ++total_objs;

                const bool covers_cursor = (cur_frame >= lf.start && cur_frame <= lf.end);
                if (covers_cursor && layer_enabled) {
                    ++active_at_cursor;
                }

                if (ver < kVerParamType || !edit->get_effect_list || !edit->get_effect_name) continue;
                int eff_num = edit->get_effect_list(obj, nullptr, 0);
                if (eff_num <= 0) continue;
                if (eff_num > 64) eff_num = 64;
                effs.resize(static_cast<size_t>(eff_num));
                int got = edit->get_effect_list(obj, effs.data(), eff_num);
                if (got <= 0) continue;
                got = (std::min)(got, eff_num);

                int heavy_stack = 0;
                int readback_hits = 0;
                std::wstring first_readback_name;

                for (int e = 0; e < got; ++e) {
                    EFFECT_HANDLE eh = effs[static_cast<size_t>(e)];
                    if (!eh) continue;
                    bool enabled = edit->get_effect_enable ? edit->get_effect_enable(eh) : true;
                    if (!enabled) continue;

                    LPCWSTR ename_raw = edit->get_effect_name(eh);
                    if (!ename_raw) continue;
                    std::wstring ename(ename_raw);

                    if (is_heavy_blur_or_outline_effect(ename)) {
                        ++heavy_stack;
                    }
                    if (is_known_readback_or_legacy_script(ename)) {
                        ++readback_hits;
                        if (first_readback_name.empty()) first_readback_name = ename;
                    }

                    if (edit->get_effect_item_value && edit->get_media_info) {
                        LPCSTR path_utf8 = edit->get_effect_item_value(eh, L"ファイル");
                        if (path_utf8 && path_utf8[0] != '\0') {
                            std::string path_copy(path_utf8);
                            std::wstring path_w = utf8_to_wide(path_copy.c_str());
                            if (!path_w.empty()) {
                                MEDIA_INFO mi{};
                                if (edit->get_media_info(path_w.c_str(), &mi, sizeof(mi))) {
                                    const int64_t mp = static_cast<int64_t>(mi.width) * static_cast<int64_t>(mi.height);
                                    if (mi.width > 4096 || mi.height > 4096 || mp > 16777216LL) {
                                        if (rep.findings.size() < 32) {
                                            char msg[256];
                                            std::snprintf(msg, sizeof(msg),
                                                          "L%d@f%d: Oversized media %dx%d (>4K) wastes VRAM",
                                                          layer + 1, lf.start, mi.width, mi.height);
                                            rep.findings.push_back(AuditFinding{ layer, lf.start, 2, msg });
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                if (heavy_stack >= 3 && rep.findings.size() < 32) {
                    char msg[256];
                    std::snprintf(msg, sizeof(msg),
                                  "L%d@f%d: %d stacked blur/glow/outline filters -> swap to PerfOpt Fast*",
                                  layer + 1, lf.start, heavy_stack);
                    rep.findings.push_back(AuditFinding{ layer, lf.start, 2, msg });
                }
                if (readback_hits > 0 && rep.findings.size() < 32) {
                    std::string nm_utf8 = wide_to_utf8(first_readback_name.c_str());
                    char msg[256];
                    std::snprintf(msg, sizeof(msg),
                                  "L%d@f%d: CPU-readback/legacy effect '%s' (%d) -> GPU stall risk",
                                  layer + 1, lf.start, nm_utf8.c_str(), readback_hits);
                    rep.findings.push_back(AuditFinding{ layer, lf.start, 1, msg });
                }
            }
        }

        rep.objects_scanned  = total_objs;
        rep.active_at_cursor = active_at_cursor;
        if (active_at_cursor >= 12) {
            char msg[256];
            std::snprintf(msg, sizeof(msg),
                          "Cursor f%d: %d overlapping active layers (high GPU overdraw)",
                          cur_frame, active_at_cursor);
            rep.findings.insert(rep.findings.begin(), AuditFinding{ -1, cur_frame, 1, msg });
        }
    } catch (...) {
    }
}

void finalize_audit_report(AuditReport& rep, double elapsed_ms) {
    rep.elapsed_ms = elapsed_ms;
    char status[256];
    std::snprintf(status, sizeof(status),
                  "Scanned %d objs / %d layers in %.2f ms -> %zu findings",
                  rep.objects_scanned, rep.layers_scanned, rep.elapsed_ms, rep.findings.size());
    rep.status_line = status;

    std::wstring wmsg = L"PerfOpt Audit: " + utf8_to_wide(status);
    log_info(wmsg.c_str());
    for (size_t i = 0; i < (std::min)(rep.findings.size(), static_cast<size_t>(6)); ++i) {
        std::wstring wf = L"  [Finding] " + utf8_to_wide(rep.findings[i].summary.c_str());
        log_warn(wf.c_str());
    }
    if (g_telemetry) {
        g_telemetry->set_audit_report(AuditReport(rep));
    }
}

}

AuditReport run_timeline_bottleneck_audit() {
    AuditReport rep{};
    rep.has_run = true;

    const double t0 = g_telemetry ? g_telemetry->qpc_us() : 0.0;
    const DWORD ver = g_host_ver.load(std::memory_order_relaxed);

    if (ver < kVerReadSection || !g_edit_handle || !g_edit_handle->call_read_section_param) {
        rep.status_line = "Audit unavailable (requires AviUtl2 >= beta42 with EDIT_HANDLE)";
        if (g_telemetry) {
            g_telemetry->set_audit_report(AuditReport(rep));
        }
        return rep;
    }

    AuditContext ctx{};
    ctx.report.has_run = true;

    if (g_edit_handle->get_edit_info) {
        g_edit_handle->get_edit_info(&ctx.info, sizeof(ctx.info));
    }

    const bool ok = g_edit_handle->call_read_section_param(&ctx, &audit_read_callback);
    const double elapsed_ms = g_telemetry ? ((g_telemetry->qpc_us() - t0) * 0.001) : 0.0;

    if (!ok) {
        rep.elapsed_ms  = elapsed_ms;
        rep.status_line = "Audit skipped: timeline busy (exporting or editing)";
        log_warn(L"PerfOpt Audit skipped: timeline busy");
        if (g_telemetry) {
            g_telemetry->set_audit_report(AuditReport(rep));
        }
        return rep;
    }

    rep = std::move(ctx.report);
    finalize_audit_report(rep, elapsed_ms);
    return rep;
}

AuditReport run_timeline_bottleneck_audit_in_section(EDIT_SECTION* edit) {
    if (!edit) {
        return run_timeline_bottleneck_audit();
    }

    const double t0 = g_telemetry ? g_telemetry->qpc_us() : 0.0;
    AuditContext ctx{};
    ctx.report.has_run = true;

    if (edit->info) {
        ctx.info = *edit->info;
    } else if (g_edit_handle && g_edit_handle->get_edit_info) {
        g_edit_handle->get_edit_info(&ctx.info, sizeof(ctx.info));
    }

    audit_read_callback(&ctx, edit);
    const double elapsed_ms = g_telemetry ? ((g_telemetry->qpc_us() - t0) * 0.001) : 0.0;
    finalize_audit_report(ctx.report, elapsed_ms);
    return ctx.report;
}

}
