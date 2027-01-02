-- Aul2Box Lazy Submodule: bus_fx (LayerBus Parallax, Follow Layout, Virtual Group & Layout Slot)
return function(B, H)
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_cos   = math.cos
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_pi    = math.pi
    local math_sin   = math.sin
    local math_sqrt  = math.sqrt
    local pcall      = pcall
    local tonumber   = tonumber
    local DEG2RAD    = math_pi / 180.0

    local saturate   = H.saturate
    local safe_clamp = H.safe_clamp

function B.bus.parallax(obj, px_depth, px_rand_on, px_dmin, px_seed, px_str, px_cx, px_cy, px_auto,
        px_cam_basis, px_camd, px_fog)

    local function vec3_norm(x, y, z, dx, dy, dz)
        local l2 = x * x + y * y + z * z
        if not (l2 > 1e-24) then return dx or 0.0, dy or 0.0, dz or 1.0 end
        local inv = 1.0 / math_sqrt(l2)
        return x * inv, y * inv, z * inv
    end

    local depth  = safe_clamp(px_depth, -2000.0, 4000.0, 400.0)
    local rand_on = (safe_clamp(px_rand_on, 0, 1, 0) >= 0.5)
    local dmin   = safe_clamp(px_dmin, -2000.0, 4000.0, 0.0)
    local pseed  = math_floor(safe_clamp(px_seed, 0, 99999, 1))
    local str    = safe_clamp(px_str, 0.0, 300.0, 100.0) * 0.01
    local vcam_x = safe_clamp(px_cx, -4000.0, 4000.0, 0.0)
    local vcam_y = safe_clamp(px_cy, -4000.0, 4000.0, 0.0)
    local autosc = (safe_clamp(px_auto, 0, 1, 0) >= 0.5)
    local use_cb = (safe_clamp(px_cam_basis, 0, 1, 1) >= 0.5)
    local ref_d  = safe_clamp(px_camd, 200.0, 4000.0, 1024.0)
    local fog_d  = safe_clamp(px_fog, 0.0, 6000.0, 0.0)

    if rand_on then
        local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        local h = math_sin((idx + 1) * 127.1 + pseed * 311.7 + (obj.layer or 0) * 53.3) * 43758.5453123
        local u = h - math_floor(h)
        depth = dmin + (depth - dmin) * u
    end

    local cam_mode, cam = 0, nil
    if raw_type(obj.getoption) == "function" then
        local ok_cm, cm = pcall(obj.getoption, "camera_mode")
        if ok_cm and raw_type(cm) == "number" then cam_mode = cm end
        if cam_mode > 0 then
            local ok_cp, cp = pcall(obj.getoption, "camera_param")
            if ok_cp and raw_type(cp) == "table" then cam = cp end
        end
    end

    local d_eff = (cam and safe_clamp(tonumber(cam.d), 100.0, 8000.0, ref_d)) or ref_d
    local eff_z = depth * str
    local scale_comp = math_max(0.05, (d_eff + eff_z) / math_max(d_eff, 100.0))

    if cam_mode > 0 then
        if use_cb and cam then
            local ex = safe_clamp(cam.x, -1e7, 1e7, 0.0)
            local ey = safe_clamp(cam.y, -1e7, 1e7, 0.0)
            local ez = safe_clamp(cam.z, -1e7, 1e7, -1024.0)
            local tx = safe_clamp(cam.tx, -1e7, 1e7, 0.0)
            local ty = safe_clamp(cam.ty, -1e7, 1e7, 0.0)
            local tz = safe_clamp(cam.tz, -1e7, 1e7, 0.0)
            local fx, fy, fz = vec3_norm(tx - ex, ty - ey, tz - ez, 0.0, 0.0, 1.0)
            local wx = safe_clamp(obj.x, -1e5, 1e5, 0.0) + safe_clamp(obj.ox, -1e5, 1e5, 0.0)
            local wy = safe_clamp(obj.y, -1e5, 1e5, 0.0) + safe_clamp(obj.oy, -1e5, 1e5, 0.0)
            local wz = safe_clamp(obj.z, -1e5, 1e5, 0.0) + safe_clamp(obj.oz, -1e5, 1e5, 0.0)
            local vx, vy, vz = wx - ex, wy - ey, wz - ez
            local cur_depth = math_max(10.0, vx * fx + vy * fy + vz * fz)
            local new_depth = math_max(10.0, cur_depth + eff_z)
            local ratio = new_depth / cur_depth
            local nwx = ex + vx * ratio
            local nwy = ey + vy * ratio
            local nwz = ez + vz * ratio
            obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + (nwx - wx)
            obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + (nwy - wy)
            obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + (nwz - wz)
            if autosc then obj.zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0) * math_max(0.05, ratio) end
        else
            obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + eff_z
            if autosc then obj.zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0) * scale_comp end
        end
    else
        local pf = 1.0 - (d_eff / math_max(120.0, d_eff + eff_z))
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) - vcam_x * pf
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) - vcam_y * pf
        if not autosc then obj.zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0) / scale_comp end
    end

    if fog_d > 1.0 and eff_z > 0.0 then
        obj.alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0) * saturate(1.0 - eff_z / fog_d))
    end
end

function B.bus.follow_layout(obj, bf_mode, bf_tslot, bf_row, bf_col, bf_seq, bf_fit, bf_pad, bf_tip_lyr, bf_frot,
        bf_rot_off, bf_tip_hide, bf_ox, bf_oy, bf_aff)

    local mode     = math_floor(safe_clamp(bf_mode, 0, 1, 0) + 0.5)
    local tslot    = math_floor(safe_clamp(bf_tslot, 1, 16, 1) + 0.5)
    local row_i    = math_floor(safe_clamp(bf_row, 1, 100, 1) + 0.5)
    local col_i    = math_floor(safe_clamp(bf_col, 1, 100, 1) + 0.5)
    local seq_m    = math_floor(safe_clamp(bf_seq, 0, 2, 0) + 0.5)
    local fit_m    = math_floor(safe_clamp(bf_fit, 0, 3, 0) + 0.5)
    local pad_px   = safe_clamp(bf_pad, 0.0, 200.0, 8.0)
    local tip_lyr  = math_floor(safe_clamp(bf_tip_lyr, 0, 100, 0) + 0.5)
    local frot     = (safe_clamp(bf_frot, 0, 1, 1) >= 0.5)
    local rot_off  = safe_clamp(bf_rot_off, -360.0, 360.0, 0.0)
    local tip_hide = (safe_clamp(bf_tip_hide, 0, 1, 0) >= 0.5)
    local add_ox   = safe_clamp(bf_ox, -2000.0, 2000.0, 0.0)
    local add_oy   = safe_clamp(bf_oy, -2000.0, 2000.0, 0.0)
    local aff      = safe_clamp(bf_aff, 0.0, 100.0, 100.0) * 0.01

    local cur_x  = safe_clamp(obj.x, -1e6, 1e6, 0.0)
    local cur_y  = safe_clamp(obj.y, -1e6, 1e6, 0.0)
    local cur_ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
    local cur_oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
    local frame  = math_floor(safe_clamp(obj.frame, 0, 10000000, 0) + 0.5)

    if mode == 0 then
        local tbl = B.bus.read_render("table_cells", obj, tslot)
        if raw_type(tbl) ~= "table" then return end
        local rows = math_max(1, math_floor(safe_clamp(tbl.rows, 1, 100, 1) + 0.5))
        local cols = math_max(1, math_floor(safe_clamp(tbl.cols, 1, 100, 1) + 0.5))
        local r0 = math_min(rows, math_max(1, row_i))
        local c0 = math_min(cols, math_max(1, col_i))
        local idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        local r, c = r0, c0
        if seq_m == 1 then
            local lin = (r0 - 1) * cols + (c0 - 1) + idx
            r = (math_floor(lin / cols) % rows) + 1
            c = (lin % cols) + 1
        elseif seq_m == 2 then
            local lin = (c0 - 1) * rows + (r0 - 1) + idx
            c = (math_floor(lin / rows) % cols) + 1
            r = (lin % rows) + 1
        end
        local cell = (raw_type(tbl[r]) == "table") and tbl[r][c] or nil
        if raw_type(cell) ~= "table" then return end
        local tx = safe_clamp(cell.cx, -1e6, 1e6, 0.0) + add_ox
        local ty = safe_clamp(cell.cy, -1e6, 1e6, 0.0) + add_oy
        obj.ox = cur_ox + (tx - (cur_x + cur_ox)) * aff
        obj.oy = cur_oy + (ty - (cur_y + cur_oy)) * aff
        if fit_m > 0 then
            local ow, oh = obj.w, obj.h
            if not ow or not oh then ow, oh = obj.getpixel() end
            if raw_type(ow) == "number" and raw_type(oh) == "number" and ow >= 1 and oh >= 1 then
                local cw = safe_clamp(cell.w, 1.0, 16384.0, ow)
                local ch = safe_clamp(cell.h, 1.0, 16384.0, oh)
                local aw = math_max(1.0, cw - pad_px * 2.0)
                local ah = math_max(1.0, ch - pad_px * 2.0)
                local sxf = aw / ow
                local syf = ah / oh
                local sc = 1.0
                if fit_m == 1 then
                    sc = math_min(sxf, syf)
                elseif fit_m == 2 then
                    sc = math_max(sxf, syf)
                else
                    sc = math_min(1.0, math_min(sxf, syf))
                end
                local cur_zm = safe_clamp(obj.zoom, 0.001, 100.0, 1.0)
                obj.zoom = math_max(0.001, cur_zm * (1.0 + (sc - 1.0) * aff))
            end
        end
    else
        local sbus = _G._AUL2_BUS and _G._AUL2_BUS.stroke_tip
        local tip = nil
        if raw_type(sbus) == "table" then
            if tip_lyr > 0 then
                tip = sbus[tip_lyr]
            else
                tip = sbus.latest or sbus[1]
            end
        end
        if raw_type(tip) ~= "table" or (tip.scene_id and tip.scene_id ~= (obj.scene_id or 0)) then
            if tip_hide then obj.alpha = 0.0 end
            return
        end
        if tip_hide and ((tip.matches and not tip:matches(obj)) or (not tip.matches and tip.frame ~= frame)) then
            obj.alpha = 0.0
            return
        end
        local tx = safe_clamp(tip.x, -1e6, 1e6, 0.0) + add_ox
        local ty = safe_clamp(tip.y, -1e6, 1e6, 0.0) + add_oy
        obj.ox = cur_ox + (tx - (cur_x + cur_ox)) * aff
        obj.oy = cur_oy + (ty - (cur_y + cur_oy)) * aff
        if frot then
            local tdeg = safe_clamp(tip.deg, -1e5, 1e5, 0.0) + rot_off
            obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + tdeg * aff
        end
    end
end

function B.bus.virtual_group(obj, pg_role, pg_slot, pg_hide_parent, pg_obj_idx, pg_delay, pg_mult, pg_pos, pg_rot,
        pg_zoom, pg_alpha, pg_child_layout, pg_cl_cnt, pg_cl_rad, pg_cl_seed, ring)
    obj = B.bind(obj)
    local DEG2RAD    = math.pi / 180.0

    local function h01_pg(i, salt, sd)
        local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
        return x - math_floor(x)
    end

    local function quat_from_euler_deg(rx, ry, rz)
        if B and raw_type(B.quat_from_euler_zyx_deg) == "function" then return B.quat_from_euler_zyx_deg(rx, ry, rz) end
        local hx, hy, hz = rx * DEG2RAD * 0.5, ry * DEG2RAD * 0.5, rz * DEG2RAD * 0.5
        local cx, sx = math_cos(hx), math_sin(hx)
        local cy, sy = math_cos(hy), math_sin(hy)
        local cz, sz = math_cos(hz), math_sin(hz)
        return cx * cy * cz - sx * sy * sz, cx * sy * sz + sx * cy * cz,
               cx * sy * cz - sx * cy * sz, cx * cy * sz + sx * sy * cz
    end

    local quat_rot = B.quat_rotate

    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.groups = _G._AUL2_BUS.groups or {}

    local role      = math_floor(safe_clamp(pg_role, 0, 1, 0))
    local slot      = B.bus.render_key(obj, math_floor(safe_clamp(pg_slot, 1, 100, 1)))
    local hide_p    = (safe_clamp(pg_hide_parent, 0, 1, 0) >= 0.5)
    local obj_idx_f = math_floor(safe_clamp(pg_obj_idx, -1, 128, -1))
    local delay     = math_floor(safe_clamp(pg_delay, 0, 120, 0))
    local mult      = safe_clamp(pg_mult, -200.0, 200.0, 100.0) * 0.01
    local u_pos     = (safe_clamp(pg_pos, 0, 1, 1) >= 0.5)
    local u_rot     = (safe_clamp(pg_rot, 0, 1, 1) >= 0.5)
    local u_zm      = (safe_clamp(pg_zoom, 0, 1, 1) >= 0.5)
    local u_alp     = (safe_clamp(pg_alpha, 0, 1, 1) >= 0.5)
    local c_lay     = math_floor(safe_clamp(pg_child_layout, 0, 2, 0))
    local cl_cnt    = math_floor(safe_clamp(pg_cl_cnt, 1, 5000, 6))
    local cl_rad    = safe_clamp(pg_cl_rad, -10000, 10000, 180)
    local cl_seed   = math_floor(safe_clamp(pg_cl_seed, -99999, 99999, 1))

    local function publish(slot,snap)
        local g = B.bus.motion_history(_G._AUL2_BUS.groups[slot],obj)
        _G._AUL2_BUS.groups[slot] = g
        if raw_type(g.head) ~= "number" then g.head = 1; g.tail = #g.order + 1 end
        B.bus.stamp_render(snap, obj)
        g.latest = snap
        if not g.history[frame] then
            g.order[g.tail] = frame
            g.tail = g.tail + 1
            while (g.tail - g.head) > 160 do
                local ev = g.order[g.head]
                g.order[g.head] = nil
                g.head = g.head + 1
                if ev ~= nil then g.history[ev] = nil end
            end
        end
        g.history[frame] = snap
    end

    if role == 0 then
        local cur_idx = math_floor(safe_clamp(obj.index, 0, 100000, 0))
        if obj_idx_f < 0 or cur_idx == obj_idx_f then
            local snap = {
                x = safe_clamp(obj.x, -1e5, 1e5, 0.0), y = safe_clamp(obj.y, -1e5, 1e5, 0.0), z = safe_clamp(obj.z, -1e5, 1e5, 0.0),
                ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0), oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0), oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0),
                rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0), ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0), rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0),
                sx = safe_clamp(obj.sx, 0.001, 100.0, 1.0), sy = safe_clamp(obj.sy, 0.001, 100.0, 1.0), sz = safe_clamp(obj.sz, 0.001, 100.0, 1.0),
                zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0), alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0)), frame = frame
            }
            publish(slot,snap)
        end
        if hide_p then obj.alpha = 0.0 end
        return
    end

    local g = _G._AUL2_BUS.groups[slot]
    if raw_type(g) ~= "table" or raw_type(g.latest) ~= "table" then return end
    if not g.latest.matches or not g.latest:matches(obj) then return end
    local source_frame = B.bus.history_frame(g,obj,frame)
    if not source_frame then return end
    local p = g.history[math_max(0, source_frame - delay)]
    if raw_type(p) ~= "table" then
        if g.latest.matches and g.latest:matches(obj) then
            p = g.latest
        else
            return
        end
    end
    local prx, pry, prz = p.rx * mult, p.ry * mult, p.rz * mult
    local pzm = math_max(0.001, 1.0 + (p.zoom - 1.0) * mult)
    local psx = math_max(0.001, 1.0 + (safe_clamp(p.sx, 0.001, 100.0, 1.0) - 1.0) * mult)
    local psy = math_max(0.001, 1.0 + (safe_clamp(p.sy, 0.001, 100.0, 1.0) - 1.0) * mult)
    local psz = math_max(0.001, 1.0 + (safe_clamp(p.sz, 0.001, 100.0, 1.0) - 1.0) * mult)

    local cx = safe_clamp(obj.x, -1e5, 1e5, 0.0) + safe_clamp(obj.ox, -1e5, 1e5, 0.0)
    local cy = safe_clamp(obj.y, -1e5, 1e5, 0.0) + safe_clamp(obj.oy, -1e5, 1e5, 0.0)
    local cz = safe_clamp(obj.z, -1e5, 1e5, 0.0) + safe_clamp(obj.oz, -1e5, 1e5, 0.0)

    local piv_x = u_pos and 0.0 or (p.x + p.ox)
    local piv_y = u_pos and 0.0 or (p.y + p.oy)
    local piv_z = u_pos and 0.0 or (p.z + p.oz)
    local s_fac = u_zm and pzm or 1.0
    local sx_fac = u_zm and (pzm * psx) or 1.0
    local sy_fac = u_zm and (pzm * psy) or 1.0
    local sz_fac = u_zm and (pzm * psz) or 1.0
    local has_rot = u_rot and (math_abs(prx) > 1e-4 or math_abs(pry) > 1e-4 or math_abs(prz) > 1e-4)
    local qw, qx, qy, qz = 1.0, 0.0, 0.0, 0.0
    if has_rot then qw, qx, qy, qz = quat_from_euler_deg(prx, pry, prz) end

    local base_alp = u_alp and saturate(1.0 + (p.alpha - 1.0) * math_abs(mult)) or 1.0

    if c_lay == 0 then
        local rel_x = (cx - piv_x) * sx_fac
        local rel_y = (cy - piv_y) * sy_fac
        local rel_z = (cz - piv_z) * sz_fac
        if has_rot then
            rel_x, rel_y, rel_z = quat_rot(qw, qx, qy, qz, rel_x, rel_y, rel_z)
        end
        if has_rot then
            local crx = safe_clamp(obj.rx, -1e5, 1e5, 0.0)
            local cry = safe_clamp(obj.ry, -1e5, 1e5, 0.0)
            local crz = safe_clamp(obj.rz, -1e5, 1e5, 0.0)
            local cw, cx0, cy0, cz0 = quat_from_euler_deg(crx, cry, crz)
            local rx1, ry1, rz1 = B.quat_to_euler_zyx_deg(B.quat_mul(qw, qx, qy, qz, cw, cx0, cy0, cz0))
            obj.rx, obj.ry, obj.rz = rx1, ry1, rz1
        end
        local tx = piv_x + rel_x + (u_pos and ((p.x + p.ox) * mult) or 0.0)
        local ty = piv_y + rel_y + (u_pos and ((p.y + p.oy) * mult) or 0.0)
        local tz = piv_z + rel_z + (u_pos and ((p.z + p.oz) * mult) or 0.0)
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + (tx - cx)
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + (ty - cy)
        obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + (tz - cz)
        if u_zm then
            obj.zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0) * pzm
            if raw_type(obj.sx) == "number" and math_abs(psx - 1.0) > 1e-6 then
                obj.sx = math_max(0.001, safe_clamp(obj.sx, 0.001, 100.0, 1.0) * psx)
            end
            if raw_type(obj.sy) == "number" and math_abs(psy - 1.0) > 1e-6 then
                obj.sy = math_max(0.001, safe_clamp(obj.sy, 0.001, 100.0, 1.0) * psy)
            end
            if raw_type(obj.sz) == "number" and math_abs(psz - 1.0) > 1e-6 then
                obj.sz = math_max(0.001, safe_clamp(obj.sz, 0.001, 100.0, 1.0) * psz)
            end
        end
        if u_alp then obj.alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0) * base_alp) end
    else
        ring = raw_type(ring)=="table" and ring or {}
        local scatter = c_lay==2 and ring.dynamic==1
        local dir = ring.reverse==1 and -1 or 1
        local arc = safe_clamp(ring.arc,0,800,100)*3.6*dir
        local phase = safe_clamp(ring.phase,-3600,3600,0)
        local shift = safe_clamp(ring.shift,-20000,20000,0)
        local first,last,stride=0,cl_cnt-1,1
        if scatter and (obj.num or 1)>1 then
            -- Distribute the requested total among independent pieces.
            stride=math_floor(safe_clamp(obj.num,1,100000,1))
            first=math_floor(safe_clamp(obj.index,0,stride-1,0))
            if first>last then obj.alpha=0; return end
        elseif ring.individual==1 then
            -- Independent pieces replace their local offsets with the new ring positions.
            cx,cy,cz=cx-(obj.ox or 0),cy-(obj.oy or 0),cz-(obj.oz or 0)
            cl_cnt=math_floor(safe_clamp(obj.num,1,100000,1))
            first=math_floor(safe_clamp(obj.index,0,cl_cnt-1,0))
            last=first
        end
        local targets={}
        if raw_type(ring.links)=="table" then
            for j=1,math_min(#ring.links-1,511),2 do
                local child=math_floor(safe_clamp(ring.links[j],0,100000,0))
                local id=ring.links[j+1]
                if child>=1 and raw_type(id)=="number" and id>=1 and id<=100 then
                    local dest=B.bus.render_key(obj,math_floor(id))
                    if dest~=slot then targets[child-1]=dest end
                end
            end
        end
        local random_copy,draw_prop,flush_props
        if scatter then
            local spatial=ring.spatial==1
            local t=safe_clamp(obj.time,-1e6,1e6,0)
            local drift=safe_clamp(ring.speed,-1000,1000,0)*t
            local spin=ring.spin
            local function rate(k)
                local value=spin
                if raw_type(spin)=="table" then value=spin[k] end
                return safe_clamp(value,-36000,36000,0)*t*.001
            end
            local sx,sy,sz=rate(1),rate(2),rate(3)
            local offset=math_abs(cl_seed)*11+(obj.index or 0)*13+1
            local function rnd(a,b,i,k)
                if obj.rand then return obj.rand(a,b,i,k) end
                return a+math_floor(h01_pg(i,k,cl_seed)*(b-a+1))
            end
            if ring.bill==1 then obj.setoption("billboard",3) end
            local prop=math_floor(safe_clamp(ring.prop,0,4,0))
            if prop>0 then
                local size=.5*s_fac*safe_clamp(ring.size,1,4000,20)
                local color=safe_clamp(ring.color,0,0xffffff,0xffffff)
                local verts={}
                local cube={1,2,3,4,8,7,6,5,2,6,7,3,5,1,4,8,1,5,6,2,8,4,3,7}
                flush_props=function()
                    if #verts>0 then obj.drawpoly(verts,(prop==1 or prop==4) and 3 or 4);verts={} end
                end
                draw_prop=function(ci,x,y,z,alpha,rx,ry,rz)
                    local i=(cl_seed<0 and -1 or 1)*(ci+1)
                    local r,g,b=math_floor(color/65536)/255,math_floor(color/256)%256/255,color%256/255
                    if ring.hue==1 then
                        local hue=(rnd(0,100,i,offset+70)-50)*.01*math.pi
                        r,g,b=math_max(0,math_sin(hue)),math_cos(hue),math_max(0,-math_sin(hue))
                    end
                    local aw,ax,ay,az=quat_from_euler_deg(rx,ry,rz)
                    local function point(u,v,w,bright)
                        local dx,dy,dz=quat_rot(aw,ax,ay,az,u*size,v*size,w*size)
                        local a=alpha*(bright or 1)
                        return {x+dx,y+dy,z+dz,r*a,g*a,b*a,alpha}
                    end
                    local function add(p) verts[#verts+1]=p end
                    if prop==1 then
                        local center,prev=point(0,0,0),point(1,0,0,.6)
                        for k=1,16 do
                            local t=k*math.pi/8
                            local nextp=point(math_cos(t),math_sin(t),0,.6)
                            add(center);add(prev);add(nextp)
                            prev=nextp
                        end
                    elseif prop==2 then
                        for k=0,3 do
                            local d=rnd(1,1000,i,offset+50+k)*.001
                            add(point((k==0 or k==3) and -d or d,k<2 and -d or d,0))
                        end
                    elseif prop==3 then
                        local p={}
                        for k=-1,1,2 do
                            p[#p+1]=point(-1,-1,k)
                            p[#p+1]=point(1,-1,k)
                            p[#p+1]=point(1,1,k)
                            p[#p+1]=point(-1,1,k)
                        end
                        for k=1,#cube do add(p[cube[k]]) end
                    else
                        local p={point(-.5,-.5,0),point(.5,-.5,0),point(.5,.5,0),point(-.5,.5,0)}
                        local north,south=point(0,0,2),point(0,0,-2)
                        for k=1,4 do
                            add(p[k%4+1]);add(p[k]);add(north)
                            add(p[k]);add(p[k%4+1]);add(south)
                        end
                    end
                    if #verts>=12288 then flush_props() end
                end
            end
            random_copy=function(ci)
                local i=(cl_seed<0 and -1 or 1)*(ci+1)
                local function sample(k) return .0001*rnd(0,10000,i,offset+k) end
                local function signed(k) return .0001*rnd(-10000,10000,i,offset+k) end
                local x,y,z=0,0,0
                -- Radial CDFs preserve uniform area/volume instead of concentrating samples at the origin.
                if ring.shape==1 then
                    local r=cl_rad*sample(1)^(spatial and (1/3) or .5)
                    local phi=math.pi*.0001*rnd(0,20000,i,offset+2)
                    if spatial then
                        local ca=1-2*sample(3)
                        local rho=r*math.sqrt(math_max(0,1-ca*ca))
                        x,y,z=r*ca,rho*math_sin(phi),rho*math_cos(phi)
                    else
                        x,y=r*math_cos(phi),r*math_sin(phi)
                    end
                elseif ring.shape==2 then
                    if spatial then
                        local h,r=sample(1)^(1/3),math.sqrt(sample(2))
                        x=cl_rad*h*r*signed(3)
                        y=cl_rad*(h-.75)*2*math.sqrt(6)/3
                        z=cl_rad*h*(3*r-2)/math.sqrt(3)
                    else
                        local h=math.sqrt(sample(1))
                        x,y=cl_rad*h*signed(2),cl_rad*(h-2/3)*math.sqrt(3)
                    end
                else
                    x,y,z=cl_rad*signed(1),cl_rad*signed(2),spatial and cl_rad*signed(3) or 0
                end
                local az=math.pi*.002*rnd(0,1000,i,offset+5)
                local dz=spatial and 1-.002*rnd(0,1000,i,offset+4) or 0
                local d=drift*math.sqrt(math_max(0,1-dz*dz))
                local function turn(axis,speed)
                    local start=ring.random_angle==1 and rnd(0,359,i,offset+5+axis) or 0
                    local sign=axis<3 and rnd(0,1,i,7+axis*2)==0 and -1 or 1
                    return start+speed*sign*rnd(0,1000,i,offset+8+axis*2)
                end
                return x+d*math_cos(az),y+d*math_sin(az),z+drift*dz,turn(1,sx),turn(2,sy),turn(3,sz)
            end
        end
        for ci = first,last,stride do
            local lx, ly, lz
            local rx,ry,rz=0,0,0
            if c_lay == 1 then
                local angle=phase+ci*arc/cl_cnt
                local ang=angle*DEG2RAD
                lx = math_cos(ang)*cl_rad
                ly = math_sin(ang)*cl_rad
                lz = ci*shift/cl_cnt
                if ring.turn==1 then rz=angle-90*dir end
                if ring.horiz==1 then
                    ly,lz=lz,ly
                    ry,rz=180-rz,0
                end
            elseif random_copy then
                lx,ly,lz,rx,ry,rz=random_copy(ci)
            else
                lx = (h01_pg(ci + 1, 11, cl_seed) * 2.0 - 1.0) * cl_rad
                ly = (h01_pg(ci + 1, 23, cl_seed) * 2.0 - 1.0) * cl_rad
                lz = (h01_pg(ci + 1, 37, cl_seed) * 2.0 - 1.0) * cl_rad
            end
            local rel_x = (cx - piv_x + lx) * s_fac
            local rel_y = (cy - piv_y + ly) * s_fac
            local rel_z = (cz - piv_z + lz) * s_fac
            if has_rot then
                rel_x, rel_y, rel_z = quat_rot(qw, qx, qy, qz, rel_x, rel_y, rel_z)
            end
            local tx = piv_x + rel_x + (u_pos and ((p.x + p.ox) * mult) or 0.0)
            local ty = piv_y + rel_y + (u_pos and ((p.y + p.oy) * mult) or 0.0)
            local tz = piv_z + rel_z + (u_pos and ((p.z + p.oz) * mult) or 0.0)
            local drx = u_rot and prx or 0.0
            local dry = u_rot and pry or 0.0
            local drz = u_rot and prz or 0.0
            drx,dry,drz=drx+rx,dry+ry,drz+rz
            if (c_lay==1 or scatter) and has_rot then
                -- The child's local orientation is applied before the parent transform.
                local rx0,ry0,rz0=obj.rx or 0,obj.ry or 0,obj.rz or 0
                local cw,cx0,cy0,cz0=quat_from_euler_deg(rx0+rx,ry0+ry,rz0+rz)
                local rx1,ry1,rz1=B.quat_to_euler_zyx_deg(B.quat_mul(qw,qx,qy,qz,cw,cx0,cy0,cz0))
                drx,dry,drz=rx1-rx0,ry1-ry0,rz1-rz0
            end
            local dest=targets[ci]
            if dest then
                publish(dest,{x=tx,y=ty,z=tz,ox=0,oy=0,oz=0,
                    rx=(obj.rx or 0)+drx,ry=(obj.ry or 0)+dry,rz=(obj.rz or 0)+drz,
                    zoom=(obj.zoom or 1)*s_fac,alpha=(obj.alpha or 1)*base_alp,frame=frame})
            end
            -- Hide only the selected copy. Its downstream children read its original alpha.
            local opacity=dest and ring.hide==1 and 0 or base_alp
            if ring.individual==1 then
                obj.ox,obj.oy,obj.oz=tx-(obj.x or 0),ty-(obj.y or 0),tz-(obj.z or 0)
                obj.rx,obj.ry,obj.rz=(obj.rx or 0)+drx,(obj.ry or 0)+dry,(obj.rz or 0)+drz
                obj.zoom,obj.alpha=(obj.zoom or 1)*s_fac,(obj.alpha or 1)*opacity
            elseif draw_prop then
                draw_prop(ci,tx-cx,ty-cy,tz-cz,opacity,drx,dry,drz)
            else
                obj.draw(tx-cx,ty-cy,tz-cz,s_fac,opacity,drx,dry,drz)
            end
        end
        if flush_props then flush_props() end
    end
end

function B.bus.layout_slot(obj, cl_mode, cl_slot, cl_inc_base, cl_append, cl_hide_src, cl_aff, cl_swap, cl_seed,
        cl_shift, cl_mx, cl_my, cl_mz, cl_irot, cl_izm, cl_ialp, cl_w_pos, cl_w_rot,
        cl_w_scl, cl_w_alp, cl_abs_pos)

    local function h01_cl(i, sd)
        local x = math_sin(i * 127.1 + sd * 311.7 + 19.3) * 43758.5453123
        return x - math_floor(x)
    end

    local mode     = math_floor(safe_clamp(cl_mode, 0, 3, 0) + 0.5)
    local slot     = math_floor(safe_clamp(cl_slot, 1, 16, 1) + 0.5)
    local inc_base = (safe_clamp(cl_inc_base, 0, 1, 0) >= 0.5)
    local app_on   = (safe_clamp(cl_append, 0, 1, 0) >= 0.5)
    local hide_src = (safe_clamp(cl_hide_src, 0, 1, 0) >= 0.5)
    local aff      = safe_clamp(cl_aff, 0.0, 100.0, 100.0) * 0.01
    local swap_m   = math_floor(safe_clamp(cl_swap, 0, 3, 0) + 0.5)
    local seed_v   = math_floor(safe_clamp(cl_seed, 0, 99999, 1) + 0.5)
    local shift_v  = math_floor(safe_clamp(cl_shift, -256, 256, 0) + 0.5)
    local mx       = safe_clamp(cl_mx, -300.0, 300.0, 100.0) * 0.01
    local my       = safe_clamp(cl_my, -300.0, 300.0, 100.0) * 0.01
    local mz       = safe_clamp(cl_mz, -300.0, 300.0, 100.0) * 0.01
    local irot     = (safe_clamp(cl_irot, 0, 1, 1) >= 0.5)
    local izm      = (safe_clamp(cl_izm, 0, 1, 1) >= 0.5)
    local ialp     = (safe_clamp(cl_ialp, 0, 1, 1) >= 0.5)
    local w_pos    = safe_clamp(cl_w_pos, 0.0, 100.0, 100.0) * 0.01
    local w_rot    = safe_clamp(cl_w_rot, 0.0, 100.0, 100.0) * 0.01
    local w_scl    = safe_clamp(cl_w_scl, 0.0, 100.0, 100.0) * 0.01
    local w_alp    = safe_clamp(cl_w_alp, 0.0, 100.0, 100.0) * 0.01
    local abs_pos  = (safe_clamp(cl_abs_pos, 0, 1, 0) >= 0.5)

    local key = B.bus.render_key(obj, slot)
    local idx   = math_floor(safe_clamp(obj.index, 0, 100000, 0))

    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.layout_slots = _G._AUL2_BUS.layout_slots or {}
    _G._AUL2_BUS.param_slots  = _G._AUL2_BUS.param_slots  or {}

    if mode == 0 then
        local st = _G._AUL2_BUS.layout_slots[key]
        if (idx == 0 and not app_on) or raw_type(st) ~= "table" or not st.matches or not st:matches(obj) then
            st = B.bus.stamp_render({items={}},obj)
            _G._AUL2_BUS.layout_slots[key] = st
        end
        local bx = inc_base and safe_clamp(obj.x, -1e6, 1e6, 0.0) or 0.0
        local by = inc_base and safe_clamp(obj.y, -1e6, 1e6, 0.0) or 0.0
        local bz = inc_base and safe_clamp(obj.z, -1e6, 1e6, 0.0) or 0.0
        local entry = {
            ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0) + bx,
            oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0) + by,
            oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0) + bz,
            rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0),
            ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0),
            rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0),
            zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0),
            alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0)),
            inc_base = inc_base
        }
        if app_on then
            st.items[#st.items + 1] = entry
        else
            st.items[idx + 1] = entry
        end
        if hide_src then obj.alpha = 0.0 end
        return
    elseif mode == 1 then
        local st = _G._AUL2_BUS.layout_slots[key]
        if raw_type(st) ~= "table" or raw_type(st.items) ~= "table" or (st.matches and not st:matches(obj)) then return end
        local n_it = #st.items
        if n_it < 1 then return end
        local ti = (idx % n_it) + 1
        if swap_m == 1 then
            ti = n_it - (idx % n_it)
        elseif swap_m == 2 then
            local perm = {}
            for i = 1, n_it do perm[i] = i end
            for i = n_it, 2, -1 do
                local j = math_floor(h01_cl(i, seed_v) * i) + 1
                if j > i then j = i end
                perm[i], perm[j] = perm[j], perm[i]
            end
            ti = perm[(idx % n_it) + 1]
        elseif swap_m == 3 then
            local k = (idx + shift_v) % n_it
            if k < 0 then k = k + n_it end
            ti = k + 1
        end
        local it = st.items[ti]
        if raw_type(it) ~= "table" then return end
        local cur_ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
        local cur_oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
        local cur_oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)
        local tx = (it.inc_base and (it.ox - safe_clamp(obj.x, -1e6, 1e6, 0.0)) or it.ox) * mx
        local ty = (it.inc_base and (it.oy - safe_clamp(obj.y, -1e6, 1e6, 0.0)) or it.oy) * my
        local tz = (it.inc_base and (it.oz - safe_clamp(obj.z, -1e6, 1e6, 0.0)) or it.oz) * mz
        obj.ox = cur_ox + (tx - cur_ox) * aff
        obj.oy = cur_oy + (ty - cur_oy) * aff
        obj.oz = cur_oz + (tz - cur_oz) * aff
        if irot then
            local crx = safe_clamp(obj.rx, -1e5, 1e5, 0.0)
            local cry = safe_clamp(obj.ry, -1e5, 1e5, 0.0)
            local crz = safe_clamp(obj.rz, -1e5, 1e5, 0.0)
            obj.rx = crx + (it.rx - crx) * aff
            obj.ry = cry + (it.ry - cry) * aff
            obj.rz = crz + (it.rz - crz) * aff
        end
        if izm then
            local czm = safe_clamp(obj.zoom, 0.001, 100.0, 1.0)
            obj.zoom = math_max(0.001, czm + (it.zoom - czm) * aff)
        end
        if ialp then
            local cal = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0))
            obj.alpha = saturate(cal + (it.alpha - cal) * aff)
        end
        return
    elseif mode == 2 then
        _G._AUL2_BUS.param_slots[key] = B.bus.stamp_render({
            x = safe_clamp(obj.x, -1e6, 1e6, 0.0), y = safe_clamp(obj.y, -1e6, 1e6, 0.0), z = safe_clamp(obj.z, -1e6, 1e6, 0.0),
            ox = safe_clamp(obj.ox, -1e6, 1e6, 0.0), oy = safe_clamp(obj.oy, -1e6, 1e6, 0.0), oz = safe_clamp(obj.oz, -1e6, 1e6, 0.0),
            cx = safe_clamp(obj.cx, -1e6, 1e6, 0.0), cy = safe_clamp(obj.cy, -1e6, 1e6, 0.0), cz = safe_clamp(obj.cz, -1e6, 1e6, 0.0),
            rx = safe_clamp(obj.rx, -1e5, 1e5, 0.0), ry = safe_clamp(obj.ry, -1e5, 1e5, 0.0), rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0),
            sx = safe_clamp(obj.sx, 0.001, 100.0, 1.0), sy = safe_clamp(obj.sy, 0.001, 100.0, 1.0), sz = safe_clamp(obj.sz, 0.001, 100.0, 1.0),
            zoom = safe_clamp(obj.zoom, 0.001, 100.0, 1.0),
            aspect = safe_clamp(obj.aspect, -1.0, 1.0, 0.0),
            alpha = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0))
        }, obj)
        return
    else
        local ps = B.bus.read_render("param_slots", obj, slot)
        if raw_type(ps) ~= "table" then return end
        if w_pos > 1e-4 then
            local cox = safe_clamp(obj.ox, -1e6, 1e6, 0.0)
            local coy = safe_clamp(obj.oy, -1e6, 1e6, 0.0)
            local coz = safe_clamp(obj.oz, -1e6, 1e6, 0.0)
            if abs_pos then
                local tx = (ps.x + ps.ox) - safe_clamp(obj.x, -1e6, 1e6, 0.0)
                local ty = (ps.y + ps.oy) - safe_clamp(obj.y, -1e6, 1e6, 0.0)
                local tz = (ps.z + ps.oz) - safe_clamp(obj.z, -1e6, 1e6, 0.0)
                obj.ox = cox + (tx - cox) * w_pos
                obj.oy = coy + (ty - coy) * w_pos
                obj.oz = coz + (tz - coz) * w_pos
            else
                obj.ox = cox + (ps.ox - cox) * w_pos
                obj.oy = coy + (ps.oy - coy) * w_pos
                obj.oz = coz + (ps.oz - coz) * w_pos
            end
            obj.cx = safe_clamp(obj.cx, -1e6, 1e6, 0.0) + (ps.cx - safe_clamp(obj.cx, -1e6, 1e6, 0.0)) * w_pos
            obj.cy = safe_clamp(obj.cy, -1e6, 1e6, 0.0) + (ps.cy - safe_clamp(obj.cy, -1e6, 1e6, 0.0)) * w_pos
            obj.cz = safe_clamp(obj.cz, -1e6, 1e6, 0.0) + (ps.cz - safe_clamp(obj.cz, -1e6, 1e6, 0.0)) * w_pos
        end
        if w_rot > 1e-4 then
            local crx = safe_clamp(obj.rx, -1e5, 1e5, 0.0)
            local cry = safe_clamp(obj.ry, -1e5, 1e5, 0.0)
            local crz = safe_clamp(obj.rz, -1e5, 1e5, 0.0)
            obj.rx = crx + (ps.rx - crx) * w_rot
            obj.ry = cry + (ps.ry - cry) * w_rot
            obj.rz = crz + (ps.rz - crz) * w_rot
        end
        if w_scl > 1e-4 then
            local czm = safe_clamp(obj.zoom, 0.001, 100.0, 1.0)
            obj.zoom = math_max(0.001, czm + (ps.zoom - czm) * w_scl)
            if raw_type(obj.sx) == "number" then obj.sx = math_max(0.001, obj.sx + (ps.sx - obj.sx) * w_scl) end
            if raw_type(obj.sy) == "number" then obj.sy = math_max(0.001, obj.sy + (ps.sy - obj.sy) * w_scl) end
            if raw_type(obj.sz) == "number" then obj.sz = math_max(0.001, obj.sz + (ps.sz - obj.sz) * w_scl) end
            if raw_type(obj.aspect) == "number" then obj.aspect = safe_clamp(obj.aspect + (ps.aspect - obj.aspect) * w_scl, -1.0, 1.0, 0.0) end
        end
        if w_alp > 1e-4 then
            local cal = saturate(safe_clamp(obj.alpha, 0.0, 1.0, 1.0))
            obj.alpha = saturate(cal + (ps.alpha - cal) * w_alp)
        end
    end
end
end
