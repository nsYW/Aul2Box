-- Aul2Box Shared FX Runtime (deduplicated runtimes for 画素3D展開, 色取得, モザイク画, ボーンIK)
local M = {}

function M.run_pixel_3d(obj, P, sync)
    local _abok, _ablib = pcall(require, "aul2box")
    local obj = _abok and _ablib.bind and _ablib.bind(obj) or obj
    local motion_time = obj.time
    local gc_mesh_mix = P.gc_mesh_mix
    local sh_prog, p3_morph, p3_lprog, gc_l_progress, gc_dot_progress = P.sh_prog, P.p3_morph, P.p3_lprog, P.gc_l_progress, P.gc_dot_progress
    local custom_ease = P.ease_mode and P.ease_mode ~= 0
    if custom_ease and P.p3_preset ~= 2 and P.p3_preset ~= 3 then
        local ease_mode, ease_id = P.ease_mode == 4 and 1 or P.ease_mode, P.ease_mode == 4 and P.ease_pick or P.ease_id
        local B = require("aul2box")
        local scope = P.p3_preset == 1 and 2 or P.timing_scope
        if scope ~= 2 then
            motion_time = B.motion_time(obj, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2)
        end
        if scope ~= 1 then
            local function ease_percent(v)
                return B.motion_ease(obj, v * 0.01, ease_mode, ease_id, P.ease_slot, P.ease_x1, P.ease_y1, P.ease_x2, P.ease_y2) * 100
            end
            if P.p3_preset == 1 then
                sh_prog = ease_percent(sh_prog)
            elseif P.p3_preset == 0 then
                p3_morph = ease_percent(p3_morph)
                p3_lprog = ease_percent(p3_lprog)
                gc_dot_progress = ease_percent(gc_dot_progress)
            else
                gc_l_progress = ease_percent(gc_l_progress)
                if P.gc_source==2 then gc_mesh_mix=ease_percent(gc_mesh_mix) end
            end
        end
    end

    local raw_type   = _G.type
    local B = package and package.loaded and package.loaded.aul2box
    if type(B) ~= "table" then
        local ok, mod = pcall(require, "aul2box")
        if not ok and package and package.path then
            local old = package.path
            local paths = old .. ";" .. old:gsub("[^;\\/]+[/\\]%?%.lua", "?.lua")
            local dir = obj and type(obj.getinfo)=="function" and obj.getinfo("script_path") or ""
            if dir~="" then paths=paths..";"..dir.."\\?.lua;"..dir.."\\..\\?.lua" end
            package.path = paths
            ok, mod = pcall(require, "aul2box")
            package.path = old
        end
        B = ok and type(mod)=="table" and mod or nil
    end
    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end


    -- Isolate the 3D backends from the host's local control bindings.
    local function render_volume(w,h,preset,lights,overlays,options)
        local custom_ease = custom_ease and (preset == 1 or P.timing_scope ~= 1)
        local math_abs   = math.abs
        local math_ceil  = math.ceil
        local math_cos   = math.cos
        local math_floor = math.floor
        local math_max   = math.max
        local math_min   = math.min
        local math_pi    = math.pi
        local math_sin   = math.sin
        local math_sqrt  = math.sqrt
        local tbl_sort   = table.sort
        local TWO_PI     = 2.0 * math_pi
        local DEG2RAD    = math_pi / 180.0

        local ok_ffi, ffi = pcall(require, "ffi")
        if not ok_ffi or raw_type(ffi) ~= "table" then ffi = nil end

        local function sat01(x)
            if not (x >= 0.0) then return 0.0 end
            if not (x <= 1.0) then return 1.0 end
            return x
        end

        local function smoothstep01(x)
            local t = sat01(x)
            return t * t * (3.0 - 2.0 * t)
        end
        local progress_curve = custom_ease and sat01 or smoothstep01

        local function hash01(i, salt, sd)
            if B and raw_type(B.rand01) == "function" then return B.rand01(sd + salt * 7919, i, salt) end
            local x = math_sin(i * 127.1 + salt * 311.7 + sd * 74.7) * 43758.5453123
            return x - math_floor(x)
        end

        local function rgb_to_hsl(r, g, b)
            local mx = math_max(r, math_max(g, b))
            local mn = math_min(r, math_min(g, b))
            local l = (mx + mn) * 0.5
            local d = mx - mn
            if d < 1e-5 then return 0.0, 0.0, l end
            local s = (l > 0.5) and (d / math_max(2.0 - mx - mn, 1e-5)) or (d / math_max(mx + mn, 1e-5))
            local h_v = 0.0
            if mx == r then
                h_v = (g - b) / d + ((g < b) and 6.0 or 0.0)
            elseif mx == g then
                h_v = (b - r) / d + 2.0
            else
                h_v = (r - g) / d + 4.0
            end
            return sat01(h_v / 6.0), sat01(s), sat01(l)
        end

        local function quat_from_euler(rx, ry, rz)
            if B and raw_type(B.quat_from_euler_zyx) == "function" then return B.quat_from_euler_zyx(rx, ry, rz) end
            local hx, hy, hz = rx * 0.5, ry * 0.5, rz * 0.5
            local cx, sx = math_cos(hx), math_sin(hx)
            local cy, sy = math_cos(hy), math_sin(hy)
            local cz, sz = math_cos(hz), math_sin(hz)
            return cx * cy * cz - sx * sy * sz, cx * sy * sz + sx * cy * cz,
                   cx * sy * cz - sx * cy * sz, cx * cy * sz + sx * sy * cz
        end

        local function quat_mul(aw, ax, ay, az, bw, bx, by, bz)
            return aw * bw - ax * bx - ay * by - az * bz,
                   aw * bx + ax * bw + ay * bz - az * by,
                   aw * by - ax * bz + ay * bw + az * bx,
                   aw * bz + ax * by - ay * bx + az * bw
        end

        local function quat_rot(qw, qx, qy, qz, vx, vy, vz)
            local tx = 2.0 * (qy * vz - qz * vy)
            local ty = 2.0 * (qz * vx - qx * vz)
            local tz = 2.0 * (qx * vy - qy * vx)
            return vx + qw * tx + (qy * tz - qz * ty),
                   vy + qw * ty + (qz * tx - qx * tz),
                   vz + qw * tz + (qx * ty - qy * tx)
        end

        local function get_rgba_ptr(buf_name)
            if raw_type(obj.getpixeldata) ~= "function" then return nil, nil, 0, 0 end
            local ok, data, pw, ph = pcall(obj.getpixeldata, buf_name, "rgba")
            if not ok or not data or raw_type(pw) ~= "number" or raw_type(ph) ~= "number" or pw <= 0 or ph <= 0 then
                return nil, nil, 0, 0
            end
            local ptr = nil
            if ffi then
                local ok_c, p = pcall(ffi.cast, "const uint8_t*", data)
                if ok_c and p ~= nil then
                    ptr = p
                    _G._AUL2_PIX_PIN = data
                end
            end
            return data, ptr, pw, ph
        end

        local function sample_pixel_rgba(ptr, pw, ph, px, py)
            local ix = math_max(0, math_min(pw - 1, math_floor(px)))
            local iy = math_max(0, math_min(ph - 1, math_floor(py)))
            if ptr ~= nil then
                local o = (iy * pw + ix) * 4
                return ptr[o] / 255.0, ptr[o + 1] / 255.0, ptr[o + 2] / 255.0, ptr[o + 3] / 255.0
            end
            local col, a = obj.getpixel(ix, iy, "col")
            if raw_type(col) ~= "number" then return 0, 0, 0, 0 end
            return math_floor(col / 65536) / 255, math_floor(col / 256) % 256 / 255, col % 256 / 255, a or 1
        end

        local function push_line_quad(verts, vn, ax, ay, az, bx, by, bz, half_w, r, g, b, a)
            local dx, dy = bx - ax, by - ay
            local len = math_sqrt(dx * dx + dy * dy)
            if len < 1e-4 then return vn end
            local nx, ny = -dy * (half_w / len), dx * (half_w / len)
            local pr, pg, pb = r * a, g * a, b * a
            verts[vn + 1] = { ax - nx, ay - ny, az, pr, pg, pb, a }
            verts[vn + 2] = { bx - nx, by - ny, bz, pr, pg, pb, a }
            verts[vn + 3] = { bx + nx, by + ny, bz, pr, pg, pb, a }
            verts[vn + 4] = { ax + nx, ay + ny, az, pr, pg, pb, a }
            return vn + 4
        end

        local function push_tri_col(verts, vn, x0, y0, z0, x1, y1, z1, x2, y2, z2, r, g, b, a)
            local pr, pg, pb = r * a, g * a, b * a
            verts[vn + 1] = { x0, y0, z0, pr, pg, pb, a }
            verts[vn + 2] = { x1, y1, z1, pr, pg, pb, a }
            verts[vn + 3] = { x2, y2, z2, pr, pg, pb, a }
            return vn + 3
        end

        local function target_shape_pos(shape_id, u, v, rad)
            if shape_id == 1 then
                local r = rad * math_sqrt(sat01(v))
                local th = u * TWO_PI
                return math_cos(th) * r, math_sin(th) * r, 0.0, 0.0, 0.0, -1.0
            elseif shape_id == 2 then
                local th = (u - 0.5) * TWO_PI
                local cy = (v - 0.5) * rad * 1.9
                return math_sin(th) * rad * 0.72, cy, math_cos(th) * rad * 0.72 - rad * 0.2, math_sin(th), 0.0, math_cos(th)
            elseif shape_id == 3 then
                local th = (u - 0.5) * TWO_PI
                local ph = (v - 0.5) * math_pi
                local cp = math_cos(ph)
                local nx, ny, nz = math_sin(th) * cp, math_sin(ph), math_cos(th) * cp
                return nx * rad * 0.85, ny * rad * 0.85, nz * rad * 0.85, nx, ny, nz
            elseif shape_id == 4 then
                local th = u * TWO_PI
                local ph = v * TWO_PI
                local R, r_t = rad * 0.68, rad * 0.28
                local cr = R + r_t * math_cos(ph)
                local nx = math_cos(ph) * math_cos(th)
                local ny = math_cos(ph) * math_sin(th)
                local nz = math_sin(ph)
                return cr * math_cos(th), cr * math_sin(th), r_t * math_sin(ph), nx, ny, nz
            elseif shape_id == 5 then
                local fc_x = math_min(2, math_floor(u * 3.0))
                local fc_y = math_min(1, math_floor(v * 2.0))
                local lu = (u * 3.0 - fc_x) * 2.0 - 1.0
                local lv = (v * 2.0 - fc_y) * 2.0 - 1.0
                local s = rad * 0.62
                local fid = fc_y * 3 + fc_x
                if fid == 0 then return lu * s, lv * s, -s, 0.0, 0.0, -1.0
                elseif fid == 1 then return lu * s, lv * s, s, 0.0, 0.0, 1.0
                elseif fid == 2 then return s, lv * s, lu * s, 1.0, 0.0, 0.0
                elseif fid == 3 then return -s, lv * s, -lu * s, -1.0, 0.0, 0.0
                elseif fid == 4 then return lu * s, -s, lv * s, 0.0, -1.0, 0.0
                else return lu * s, s, -lv * s, 0.0, 1.0, 0.0 end
            end
            return (u - 0.5) * rad * 2.0, (v - 0.5) * rad * 2.0, 0.0, 0.0, 0.0, -1.0
        end

        local function blinn_phong(r, g, b, nx, ny, nz, lx, ly, lz, spec_s, lcr, lcg, lcb)
            local nl = math_abs(nx * lx + ny * ly + nz * lz)
            local hx, hy, hz = lx, ly, lz - 1.0
            local hl = math_sqrt(hx * hx + hy * hy + hz * hz) + 1e-6
            local ndh = math_max(0.0, math_abs((nx * hx + ny * hy + nz * hz) / hl))
            local sp = (ndh ^ 20.0) * spec_s * 0.65
            local diff = 0.28 + 0.78 * nl
            return sat01(r * diff * lcr + sp * lcr),
                   sat01(g * diff * lcg + sp * lcg),
                   sat01(b * diff * lcb + sp * lcb)
        end

        local function blinn_phong_cube(r, g, b, nx, ny, nz, lx, ly, lz, spec_s, lcr, lcg, lcb)
            local ndl = nx * lx + ny * ly + nz * lz
            local diff_l = (ndl > 0.0) and ndl or 0.0
            local wrap = math_max(0.0, (ndl + 0.35) / 1.35) * 0.14
            local hemi = 0.22 + 0.16 * (0.5 - 0.5 * ny)
            local rim = (1.0 - math_min(1.0, math_abs(nz)))
            local rim_s = rim * rim * 0.16 * (0.35 + 0.65 * spec_s)
            local hx, hy, hz = lx, ly, lz - 1.0
            local hl = math_sqrt(hx * hx + hy * hy + hz * hz) + 1e-6
            local ndh = (nx * hx + ny * hy + nz * hz) / hl
            local sp = (ndh > 0.0) and ((ndh ^ 24.0) * spec_s * 0.62) or 0.0
            local diff = hemi + wrap + 0.82 * diff_l
            return sat01(r * diff * lcr + (sp + rim_s) * lcr),
                   sat01(g * diff * lcg + (sp + rim_s) * lcg),
                   sat01(b * diff * lcb + (sp + rim_s) * lcb)
        end

        local function blinn_phong_multi(r, g, b, nx, ny, nz, lights, spec_s)
            local dr, dg, db = 0.24 * r, 0.24 * g, 0.24 * b
            local sr, sg, sb = 0.0, 0.0, 0.0
            for li = 1, #lights do
                local lt = lights[li]
                local nl = math_abs(nx * lt.lx + ny * lt.ly + nz * lt.lz)
                local ndh = math_max(0.0, math_abs(nx * lt.hx + ny * lt.hy + nz * lt.hz))
                local sp = (ndh ^ 20.0) * spec_s * 0.60 * lt.inten
                local df = 0.76 * nl * lt.inten
                dr = dr + r * df * lt.r; dg = dg + g * df * lt.g; db = db + b * df * lt.b
                sr = sr + sp * lt.r; sg = sg + sp * lt.g; sb = sb + sp * lt.b
            end
            return sat01(dr + sr), sat01(dg + sg), sat01(db + sb)
        end

        local function blinn_phong_cube_multi(r, g, b, nx, ny, nz, lights, spec_s)
            local hemi = 0.22 + 0.16 * (0.5 - 0.5 * ny)
            local rim = 1.0 - math_min(1.0, math_abs(nz))
            local rim_s = rim * rim * 0.15 * (0.35 + 0.65 * spec_s)
            local dr, dg, db = r * hemi, g * hemi, b * hemi
            local sr, sg, sb = rim_s, rim_s, rim_s
            for li = 1, #lights do
                local lt = lights[li]
                local ndl = nx * lt.lx + ny * lt.ly + nz * lt.lz
                local diff_l = (ndl > 0.0) and ndl or 0.0
                local wrap = math_max(0.0, (ndl + 0.35) / 1.35) * 0.12
                local ndh = nx * lt.hx + ny * lt.hy + nz * lt.hz
                local sp = (ndh > 0.0) and ((ndh ^ 24.0) * spec_s * 0.58 * lt.inten) or 0.0
                local df = (wrap + 0.80 * diff_l) * lt.inten
                dr = dr + r * df * lt.r; dg = dg + g * df * lt.g; db = db + b * df * lt.b
                sr = sr + sp * lt.r; sg = sg + sp * lt.g; sb = sb + sp * lt.b
            end
            return sat01(dr + sr), sat01(dg + sg), sat01(db + sb)
        end

        local function sort_desc_z(a, b) return a.z > b.z end
        local function sort_desc_rz(a, b) return a.rz > b.rz end

        local F_I0 = { 1, 6, 2, 5, 5, 4 }
        local F_I1 = { 2, 5, 6, 1, 6, 3 }
        local F_I2 = { 3, 8, 7, 4, 2, 7 }
        local F_I3 = { 4, 7, 3, 8, 1, 8 }

        local function run_shatter_3d(w, h, qw, qx, qy, qz, spec_s, fog_d, cam3d, pad_px, sd, lights)
            local kind   = math_floor(safe_clamp(P.sh_kind, 0, 2, 2))
            local order  = math_floor(safe_clamp(P.sh_order, 0, 3, 0))
            local prog   = safe_clamp(sh_prog, 0.0, 100.0, 45.0) * 0.01
            local req_c  = math_floor(safe_clamp(P.sh_cell, 6, 96, 20))
            local force  = safe_clamp(P.sh_force, 0.0, 1500.0, 360.0)
            local grav   = safe_clamp(P.sh_grav, -800.0, 800.0, 180.0)
            local spin_r = safe_clamp(P.sh_spin, 0.0, 1080.0, 270.0) * DEG2RAD
            local thick  = safe_clamp(P.sh_thick, 0.0, 80.0, 14.0)
            local stg    = safe_clamp(P.sh_stagger, 0.0, 90.0, 35.0) * 0.01
            local fade_r = safe_clamp(P.sh_fade, 0.0, 100.0, 30.0) * 0.01

            local _pix_pin, ptr, pw, ph = get_rgba_ptr("object")
            if pw <= 0 or ph <= 0 then pw, ph = w, h end

            local step = req_c
            if P.sh_legacy == 1 then
                local limit = kind == 2 and 900 or 1100
                step = math_max(step, math_ceil(math_sqrt(w * h / limit)))
            end
            local cols = math_max(1, math_floor((w + step - 1) / step))
            local rows = math_max(1, math_floor((h + step - 1) / step))
            local hw, hh = w * 0.5, h * 0.5
            local diag = math_sqrt(hw * hw + hh * hh) + 1e-4
            local inv_w, inv_h = 1.0 / math_max(w, 1), 1.0 / math_max(h, 1)
            local sx_r, sy_r = pw * inv_w, ph * inv_h
            local span = math_max(1.0 - stg, 0.08)
            local persp = 1150.0

            -- Sort indices only. Dense columns avoid a table and hash slots per fragment.
            local indices, cells, sn = {}, {}, 0
            local xs, ys, zs, alphas = {}, {}, {}, {}
            local rw, rx, ry, rz = {}, {}, {}, {}
            local red, green, blue = {}, {}, {}
            for gy = 0, rows - 1 do
                local y0 = gy * step
                local y1 = math_min(h, y0 + step)
                local cy_p = (y0 + y1) * 0.5
                local sy = math_min(ph - 1, cy_p * sy_r)
                for gx = 0, cols - 1 do
                    local x0 = gx * step
                    local x1 = math_min(w, x0 + step)
                    local cx_p = (x0 + x1) * 0.5
                    local r, g, b, a = sample_pixel_rgba(ptr, pw, ph, math_min(pw - 1, cx_p * sx_r), sy)
                    if a > 0.05 then
                        local id = gy * cols + gx + 1
                        local lx0, ly0 = x0 - hw, y0 - hh
                        local lx1, ly1 = x1 - hw, y1 - hh
                        local cx, cy = (lx0 + lx1) * 0.5, (ly0 + ly1) * 0.5
                        local ord
                        if order == 0 then
                            ord = sat01(math_sqrt(cx * cx + cy * cy) / diag)
                        elseif order == 1 then
                            ord = 1.0 - sat01(math_sqrt(cx * cx + cy * cy) / diag)
                        elseif order == 2 then
                            ord = sat01(cx_p * inv_w)
                        else
                            ord = hash01(id, 13, sd)
                        end
                        local lt = sat01((prog - ord * stg) / span)
                        local lt_e = custom_ease and lt or lt * lt * (3.0 - 2.0 * lt)
                        local dir_l = math_sqrt(cx * cx + cy * cy) + 1e-3
                        local jx = (hash01(id, 1, sd) - 0.5) * 1.4
                        local jy = (hash01(id, 2, sd) - 0.5) * 1.4
                        local jz = (hash01(id, 3, sd) - 0.5) * 2.2
                        local dx = (cx / dir_l + jx * 0.45) * force * lt_e
                        local dy = (cy / dir_l + jy * 0.45) * force * lt_e + grav * lt * lt
                        local dz = jz * force * 0.85 * lt_e
                        if force > 1.0 and lt_e > 1e-4 and B and raw_type(B.curl_3d) == "function" then
                            local nx, ny, nz = B.curl_3d(cx * 0.008, cy * 0.008, lt * 2.0, sd)
                            dx = dx + nx * force * 0.25 * lt_e
                            dy = dy + ny * force * 0.25 * lt_e
                            dz = dz + nz * force * 0.25 * lt_e
                        end
                        local wx, wy, wz = cx + dx, cy + dy, dz
                        if not cam3d then
                            wx, wy, wz = quat_rot(qw, qx, qy, qz, wx, wy, wz)
                        end
                        local fog_f = (fog_d > 1.0 and wz > 0.0) and sat01(1.0 - wz / fog_d) or 1.0
                        local al = sat01(a * fog_f * (1.0 - fade_r * lt_e))
                        if al > 0.01 then
                            local srx = (hash01(id, 4, sd) - 0.5) * 2.0 * spin_r * lt
                            local sry = (hash01(id, 5, sd) - 0.5) * 2.0 * spin_r * lt
                            local srz = (hash01(id, 6, sd) - 0.5) * 2.0 * spin_r * lt
                            local sqw, sqx, sqy, sqz = quat_from_euler(srx, sry, srz)
                            if not cam3d then
                                sqw, sqx, sqy, sqz = quat_mul(qw, qx, qy, qz, sqw, sqx, sqy, sqz)
                            end
                            sn = sn + 1
                            indices[sn], cells[sn] = sn, id - 1
                            xs[sn], ys[sn], zs[sn], alphas[sn] = wx, wy, wz, al
                            rw[sn], rx[sn], ry[sn], rz[sn] = sqw, sqx, sqy, sqz
                            if kind == 2 then red[sn], green[sn], blue[sn] = r, g, b end
                        end
                    end
                end
            end
            _pix_pin, ptr, _dmap_pin, dptr, _G._AUL2_PIX_PIN = nil, nil, nil, nil, nil

            if not cam3d and sn > 1 then
                tbl_sort(indices, function(a, b) return zs[a] > zs[b] end)
            end

            local sh = {}
            local function unpack_shard(index)
                local id = cells[index]
                local x0, y0 = (id % cols) * step, math_floor(id / cols) * step
                local x1, y1 = math_min(w, x0 + step), math_min(h, y0 + step)
                sh.hw_s, sh.hh_s = (x1 - x0) * 0.5, (y1 - y0) * 0.5
                sh.qw, sh.qx, sh.qy, sh.qz = rw[index], rx[index], ry[index], rz[index]
                sh.a = alphas[index]
                if kind == 2 then
                    sh.r, sh.g, sh.b = red[index], green[index], blue[index]
                else
                    sh.u0, sh.v0, sh.u1, sh.v1 = x0 * inv_w, y0 * inv_h, x1 * inv_w, y1 * inv_h
                end
                return xs[index], ys[index], zs[index]
            end

            -- 12,288 is divisible by both four-vertex faces and six-vertex triangle pairs.
            local vertices, used, drew = {}, 0, false
            local batch_size = 12288
            local stride = kind == 1 and 3 or 4
            local function flush(alpha)
                if used == 0 then return end
                for i = #vertices, used + 1, -1 do vertices[i] = nil end
                obj.drawpoly(vertices, stride, alpha)
                used, drew = 0, true
            end
            local function vertex(x, y, z, a, b, c, d)
                used = used + 1
                local v = vertices[used]
                if not v then v = {}; vertices[used] = v end
                v[1], v[2], v[3], v[4], v[5], v[6], v[7] = x, y, z, a, b, c, d
            end

            local tw = math_min(8192, math_max(w, math_floor(w + pad_px * 2)))
            local th = math_min(8192, math_max(h, math_floor(h + pad_px * 2)))
            if not cam3d then
                if kind ~= 2 then obj.copybuffer("cache:aul2_p3_sh", "object") end
                obj.setoption("drawtarget", "tempbuffer", tw, th)
                obj.clearbuffer("tempbuffer", tw, th)
                if kind ~= 2 then obj.copybuffer("object", "cache:aul2_p3_sh") end
            end

            if kind == 2 then
                -- 6-face Blinn-Phong lit 3D cuboid shards
                local px_c, py_c, pz_c = {}, {}, {}
                local vis_f, vis_z = {}, {}
                local fnx, fny, fnz = {}, {}, {}
                local off_x, off_y, off_z = {}, {}, {}
                local hsz = math_max(1.0, thick * 0.5)
                local prev_cull = nil
                if cam3d and raw_type(obj.getoption) == "function" then
                    prev_cull = obj.getoption("culling")
                    obj.setoption("culling", 1)
                end
                for i = 1, sn do
                    local cx, cy, cz = unpack_shard(indices[i])
                    if cam3d or cz + persp > 80.0 then
                        local axx, axy, axz = quat_rot(sh.qw, sh.qx, sh.qy, sh.qz, 1.0, 0.0, 0.0)
                        local ayx, ayy, ayz = quat_rot(sh.qw, sh.qx, sh.qy, sh.qz, 0.0, 1.0, 0.0)
                        local azx, azy, azz = quat_rot(sh.qw, sh.qx, sh.qy, sh.qz, 0.0, 0.0, 1.0)
                        local exx, exy, exz = axx * sh.hw_s, axy * sh.hw_s, axz * sh.hw_s
                        local eyx, eyy, eyz = ayx * sh.hh_s, ayy * sh.hh_s, ayz * sh.hh_s
                        local ezx, ezy, ezz = azx * hsz,     azy * hsz,     azz * hsz

                        local c1x, c1y, c1z = cx - exx - eyx - ezx, cy - exy - eyy - ezy, cz - exz - eyz - ezz
                        local c2x, c2y, c2z = cx + exx - eyx - ezx, cy + exy - eyy - ezy, cz + exz - eyz - ezz
                        local c3x, c3y, c3z = cx + exx + eyx - ezx, cy + exy + eyy - ezy, cz + exz + eyz - ezz
                        local c4x, c4y, c4z = cx - exx + eyx - ezx, cy - exy + eyy - ezy, cz - exz + eyz - ezz
                        local c5x, c5y, c5z = cx - exx - eyx + ezx, cy - exy - eyy + ezy, cz - exz - eyz + ezz
                        local c6x, c6y, c6z = cx + exx - eyx + ezx, cy + exy - eyy + ezy, cz + exz - eyz + ezz
                        local c7x, c7y, c7z = cx + exx + eyx + ezx, cy + exy + eyy + ezy, cz + exz + eyz + ezz
                        local c8x, c8y, c8z = cx - exx + eyx + ezx, cy - exy + eyy + ezy, cz - exz + eyz + ezz

                        fnx[1], fnx[2], fnx[3], fnx[4], fnx[5], fnx[6] = -azx, azx, axx, -axx, -ayx, ayx
                        fny[1], fny[2], fny[3], fny[4], fny[5], fny[6] = -azy, azy, axy, -axy, -ayy, ayy
                        fnz[1], fnz[2], fnz[3], fnz[4], fnz[5], fnz[6] = -azz, azz, axz, -axz, -ayz, ayz

                        if cam3d then
                            px_c[1], py_c[1], pz_c[1] = c1x, c1y, c1z
                            px_c[2], py_c[2], pz_c[2] = c2x, c2y, c2z
                            px_c[3], py_c[3], pz_c[3] = c3x, c3y, c3z
                            px_c[4], py_c[4], pz_c[4] = c4x, c4y, c4z
                            px_c[5], py_c[5], pz_c[5] = c5x, c5y, c5z
                            px_c[6], py_c[6], pz_c[6] = c6x, c6y, c6z
                            px_c[7], py_c[7], pz_c[7] = c7x, c7y, c7z
                            px_c[8], py_c[8], pz_c[8] = c8x, c8y, c8z
                            for f = 1, 6 do
                                local lr_c, lg_c, lb_c = blinn_phong_cube_multi(sh.r, sh.g, sh.b, fnx[f], fny[f], fnz[f], lights, spec_s)
                                local pr, pg, pb = lr_c * sh.a, lg_c * sh.a, lb_c * sh.a
                                local k0, k1, k2, k3 = F_I0[f], F_I1[f], F_I2[f], F_I3[f]
                                vertex(px_c[k0], py_c[k0], pz_c[k0], pr, pg, pb, sh.a)
                                vertex(px_c[k1], py_c[k1], pz_c[k1], pr, pg, pb, sh.a)
                                vertex(px_c[k2], py_c[k2], pz_c[k2], pr, pg, pb, sh.a)
                                vertex(px_c[k3], py_c[k3], pz_c[k3], pr, pg, pb, sh.a)
                                if used == batch_size then flush(1.0) end
                            end
                        else
                            local s1 = persp / math_max(80.0, persp + c1z)
                            local s2 = persp / math_max(80.0, persp + c2z)
                            local s3 = persp / math_max(80.0, persp + c3z)
                            local s4 = persp / math_max(80.0, persp + c4z)
                            local s5 = persp / math_max(80.0, persp + c5z)
                            local s6 = persp / math_max(80.0, persp + c6z)
                            local s7 = persp / math_max(80.0, persp + c7z)
                            local s8 = persp / math_max(80.0, persp + c8z)
                            px_c[1], py_c[1] = c1x * s1, c1y * s1
                            px_c[2], py_c[2] = c2x * s2, c2y * s2
                            px_c[3], py_c[3] = c3x * s3, c3y * s3
                            px_c[4], py_c[4] = c4x * s4, c4y * s4
                            px_c[5], py_c[5] = c5x * s5, c5y * s5
                            px_c[6], py_c[6] = c6x * s6, c6y * s6
                            px_c[7], py_c[7] = c7x * s7, c7y * s7
                            px_c[8], py_c[8] = c8x * s8, c8y * s8

                            off_x[1], off_x[2], off_x[3], off_x[4], off_x[5], off_x[6] = -ezx, ezx, exx, -exx, -eyx, eyx
                            off_y[1], off_y[2], off_y[3], off_y[4], off_y[5], off_y[6] = -ezy, ezy, exy, -exy, -eyy, eyy
                            off_z[1], off_z[2], off_z[3], off_z[4], off_z[5], off_z[6] = -ezz, ezz, exz, -exz, -eyz, eyz

                            local vc = 0
                            for f = 1, 6 do
                                local fcx, fcy, fcz = cx + off_x[f], cy + off_y[f], cz + off_z[f]
                                if fnx[f] * fcx + fny[f] * fcy + fnz[f] * (fcz + persp) < 0.0 then
                                    vc = vc + 1
                                    vis_f[vc] = f
                                    vis_z[vc] = fcz
                                end
                            end
                            if vc == 2 and vis_z[1] < vis_z[2] then
                                vis_f[1], vis_f[2] = vis_f[2], vis_f[1]
                            elseif vc == 3 then
                                if vis_z[1] < vis_z[2] then vis_f[1], vis_f[2] = vis_f[2], vis_f[1]; vis_z[1], vis_z[2] = vis_z[2], vis_z[1] end
                                if vis_z[2] < vis_z[3] then vis_f[2], vis_f[3] = vis_f[3], vis_f[2]; vis_z[2], vis_z[3] = vis_z[3], vis_z[2] end
                                if vis_z[1] < vis_z[2] then vis_f[1], vis_f[2] = vis_f[2], vis_f[1] end
                            end
                            for vi = 1, vc do
                                local f = vis_f[vi]
                                local lr_c, lg_c, lb_c = blinn_phong_cube_multi(sh.r, sh.g, sh.b, fnx[f], fny[f], fnz[f], lights, spec_s)
                                local pr, pg, pb = lr_c * sh.a, lg_c * sh.a, lb_c * sh.a
                                local k0, k1, k2, k3 = F_I0[f], F_I1[f], F_I2[f], F_I3[f]
                                vertex(px_c[k0], py_c[k0], 0.0, pr, pg, pb, sh.a)
                                vertex(px_c[k1], py_c[k1], 0.0, pr, pg, pb, sh.a)
                                vertex(px_c[k2], py_c[k2], 0.0, pr, pg, pb, sh.a)
                                vertex(px_c[k3], py_c[k3], 0.0, pr, pg, pb, sh.a)
                                if used == batch_size then flush(1.0) end
                            end
                        end
                    end
                end
                flush(1.0)
                if prev_cull ~= nil then obj.setoption("culling", prev_cull) end
            else
                -- Preserve the original opacity bucket order across draw calls.
                for bi = 1, 4 do
                    for i = 1, sn do
                        local alpha = alphas[indices[i]]
                        if alpha > (bi - 1) * 0.25 and alpha <= bi * 0.25 then
                            local cx, cy, cz = unpack_shard(indices[i])
                            if cam3d or cz + persp > 80.0 then
                                local exx, exy, exz = quat_rot(sh.qw, sh.qx, sh.qy, sh.qz, sh.hw_s, 0.0, 0.0)
                                local eyx, eyy, eyz = quat_rot(sh.qw, sh.qx, sh.qy, sh.qz, 0.0, sh.hh_s, 0.0)
                                local p0x, p0y, p0z = cx - exx - eyx, cy - exy - eyy, cz - exz - eyz
                                local p1x, p1y, p1z = cx + exx - eyx, cy + exy - eyy, cz + exz - eyz
                                local p2x, p2y, p2z = cx + exx + eyx, cy + exy + eyy, cz + exz + eyz
                                local p3x, p3y, p3z = cx - exx + eyx, cy - exy + eyy, cz - exz + eyz
                                if not cam3d then
                                    local s0 = persp / math_max(80.0, persp + p0z)
                                    local s1 = persp / math_max(80.0, persp + p1z)
                                    local s2 = persp / math_max(80.0, persp + p2z)
                                    local s3 = persp / math_max(80.0, persp + p3z)
                                    p0x, p0y, p0z = p0x * s0, p0y * s0, 0.0
                                    p1x, p1y, p1z = p1x * s1, p1y * s1, 0.0
                                    p2x, p2y, p2z = p2x * s2, p2y * s2, 0.0
                                    p3x, p3y, p3z = p3x * s3, p3y * s3, 0.0
                                end
                                if kind == 0 then
                                    vertex(p0x, p0y, p0z, sh.u0, sh.v0)
                                    vertex(p1x, p1y, p1z, sh.u1, sh.v0)
                                    vertex(p2x, p2y, p2z, sh.u1, sh.v1)
                                    vertex(p3x, p3y, p3z, sh.u0, sh.v1)
                                else
                                    vertex(p0x, p0y, p0z, sh.u0, sh.v0)
                                    vertex(p1x, p1y, p1z, sh.u1, sh.v0)
                                    vertex(p2x, p2y, p2z, sh.u1, sh.v1)
                                    vertex(p0x, p0y, p0z, sh.u0, sh.v0)
                                    vertex(p2x, p2y, p2z, sh.u1, sh.v1)
                                    vertex(p3x, p3y, p3z, sh.u0, sh.v1)
                                end
                                if used == batch_size then flush(bi * 0.25) end
                            end
                        end
                    end
                    flush(bi * 0.25)
                end
            end
            if not drew and cam3d then obj.alpha = 0.0 end

            if not cam3d then
                obj.copybuffer("object", "tempbuffer")
                obj.setoption("drawtarget", "framebuffer")
            end
        end

        local function run_retro_25d(w, h, qw, qx, qy, qz, fog_d, cam3d, pad_px, lights)
            local style  = math_floor(safe_clamp(P.ret_style, 0, 2, 0))
            local cell   = math_floor(safe_clamp(P.ret_cell, 2, 80, 12))
            local vox_h  = safe_clamp(P.ret_depth, 4.0, 400.0, 110.0)
            local l_int  = safe_clamp(P.ret_light, 0.0, 2.0, 1.15)
            local cull_o = (safe_clamp(P.ret_cull, 0, 1, 1) >= 0.5)

            local _pix_pin, ptr, pw, ph = get_rgba_ptr("object")
            if pw <= 0 or ph <= 0 then pw, ph = w, h end

            local is_1px = (style == 0)
            local max_voxels = is_1px and 2200.0 or 1100.0
            local min_step = is_1px and math_max(1, math_ceil(math_sqrt((w * h) / max_voxels)))
                                   or math_max(cell, math_max(4, math_ceil(math_sqrt((w * h) / max_voxels))))
            local step = is_1px and math_max(min_step, math_min(cell, min_step * 2)) or min_step
            local cols = math_max(1, math_floor((w + step - 1) / step))
            local rows = math_max(1, math_floor((h + step - 1) / step))
            local hw, hh = w * 0.5, h * 0.5
            local persp = 1150.0
            local hs = is_1px and (step * 0.5) or (step * 0.46)
            local sx_r = pw / math_max(w, 1)
            local sy_r = ph / math_max(h, 1)

            local occ = (cull_o and is_1px) and {} or nil
            local cubes, cn = {}, 0
            for gy = 0, rows - 1 do
                local py = math_min(h - 1, math_floor((gy + 0.5) * step))
                local sy = py * sy_r
                for gx = 0, cols - 1 do
                    local px = math_min(w - 1, math_floor((gx + 0.5) * step))
                    local r, g, b, a = sample_pixel_rgba(ptr, pw, ph, px * sx_r, sy)
                    if a > 0.08 then
                        local lum = 0.2126 * r + 0.7152 * g + 0.0722 * b
                        local ext
                        if is_1px then
                            ext = vox_h
                        elseif style == 2 then
                            local lv = math_floor(lum * 5.0 + 0.5) * 0.2
                            ext = 6.0 + lv * vox_h
                        else
                            ext = 4.0 + lum * vox_h
                        end
                        local cx, cy = px - hw, py - hh
                        local cz_local = is_1px and 0.0 or (-ext * 0.5)
                        local cz_fog = cz_local
                        if not cam3d then
                            _, _, cz_fog = quat_rot(qw, qx, qy, qz, cx, cy, cz_local)
                        end
                        local fog_f = (fog_d > 1.0 and cz_fog > 0.0) and sat01(1.0 - cz_fog / fog_d) or 1.0
                        cn = cn + 1
                        cubes[cn] = { cx = cx, cy = cy, gx = gx, gy = gy, ext = ext, z = cz_fog, r = r, g = g, b = b, a = sat01(a * fog_f) }
                        if occ then occ[gy * cols + gx + 1] = true end
                    end
                end
            end
            _pix_pin, ptr, _dmap_pin, dptr, _G._AUL2_PIX_PIN = nil, nil, nil, nil, nil

            if not cam3d and cn > 1 then tbl_sort(cubes, sort_desc_z) end

            local faces = {
                { 1, 2, 3, 4,  0,  0, -1, 0,  0 }, { 5, 8, 7, 6,  0,  0,  1, 0,  0 },
                { 1, 5, 6, 2,  0, -1,  0, 0, -1 }, { 4, 3, 7, 8,  0,  1,  0, 0,  1 },
                { 2, 6, 7, 3,  1,  0,  0, 1,  0 }, { 1, 4, 8, 5, -1,  0,  0,-1,  0 }
            }
            local f_sr, f_sg, f_sb = {}, {}, {}
            local f_vis = {}
            for f = 1, 6 do
                local fc = faces[f]
                local nx, ny, nz = fc[5], fc[6], fc[7]
                if not cam3d then nx, ny, nz = quat_rot(qw, qx, qy, qz, nx, ny, nz) end
                f_vis[f] = cam3d or (nz < 0.05)
                local sr, sg, sb = 0.28, 0.28, 0.28
                for li = 1, #lights do
                    local lt = lights[li]
                    local ndl = math_max(0.0, nx * lt.lx + ny * lt.ly + nz * lt.lz) * 0.78 * l_int * lt.inten
                    sr = sr + ndl * lt.r; sg = sg + ndl * lt.g; sb = sb + ndl * lt.b
                end
                f_sr[f], f_sg[f], f_sb[f] = sr, sg, sb
            end

            local verts, vn = {}, 0
            local sx_v, sy_v, sz_v = {}, {}, {}
            local px_k, py_k, pz_k = {}, {}, {}
            for i = 1, cn do
                local c = cubes[i]
                local zf = is_1px and (-c.ext * 0.5) or (-c.ext)
                local zb = is_1px and (c.ext * 0.5) or 0.0
                local cx, cy = c.cx, c.cy
                px_k[1], py_k[1], pz_k[1] = cx - hs, cy - hs, zf
                px_k[2], py_k[2], pz_k[2] = cx + hs, cy - hs, zf
                px_k[3], py_k[3], pz_k[3] = cx + hs, cy + hs, zf
                px_k[4], py_k[4], pz_k[4] = cx - hs, cy + hs, zf
                px_k[5], py_k[5], pz_k[5] = cx - hs, cy - hs, zb
                px_k[6], py_k[6], pz_k[6] = cx + hs, cy - hs, zb
                px_k[7], py_k[7], pz_k[7] = cx + hs, cy + hs, zb
                px_k[8], py_k[8], pz_k[8] = cx - hs, cy + hs, zb

                for k = 1, 8 do
                    if cam3d then
                        sx_v[k], sy_v[k], sz_v[k] = px_k[k], py_k[k], pz_k[k]
                    else
                        local rx, ry, rz = quat_rot(qw, qx, qy, qz, px_k[k], py_k[k], pz_k[k])
                        local psc = persp / math_max(120.0, persp + rz)
                        sx_v[k], sy_v[k], sz_v[k] = rx * psc, ry * psc, 0.0
                    end
                end
                for f = 1, 6 do
                    if f_vis[f] then
                        local fc = faces[f]
                        local culled = false
                        if occ and (fc[8] ~= 0 or fc[9] ~= 0) then
                            local ngx, ngy = c.gx + fc[8], c.gy + fc[9]
                            if ngx >= 0 and ngx < cols and ngy >= 0 and ngy < rows and occ[ngy * cols + ngx + 1] then
                                culled = true
                            end
                        end
                        if not culled then
                            local rr = sat01(c.r * f_sr[f])
                            local gg = sat01(c.g * f_sg[f])
                            local bb = sat01(c.b * f_sb[f])
                            local pr, pg, pb = rr * c.a, gg * c.a, bb * c.a
                            verts[vn + 1] = { sx_v[fc[1]], sy_v[fc[1]], sz_v[fc[1]], pr, pg, pb, c.a }
                            verts[vn + 2] = { sx_v[fc[2]], sy_v[fc[2]], sz_v[fc[2]], pr, pg, pb, c.a }
                            verts[vn + 3] = { sx_v[fc[3]], sy_v[fc[3]], sz_v[fc[3]], pr, pg, pb, c.a }
                            verts[vn + 4] = { sx_v[fc[4]], sy_v[fc[4]], sz_v[fc[4]], pr, pg, pb, c.a }
                            vn = vn + 4
                        end
                    end
                end
            end

            if cam3d then
                if vn >= 4 then
                    obj.drawpoly(verts, 4, 1.0)
                else
                    obj.alpha = 0.0
                    return
                end
            else
                local tw = math_min(8192, math_max(w, math_floor(w + pad_px * 2)))
                local th = math_min(8192, math_max(h, math_floor(h + pad_px * 2)))
                obj.setoption("drawtarget", "tempbuffer", tw, th)
                obj.clearbuffer("tempbuffer", tw, th)
                if vn >= 4 then obj.drawpoly(verts, 4, 1.0) end
                obj.copybuffer("object", "tempbuffer")
                obj.setoption("drawtarget", "framebuffer")
            end
        end

        local function run_extrude_stack(w, h, qw, qx, qy, qz, cam3d, pad_px)
            local method    = math_floor(safe_clamp(P.ex_method, 0, 1, 0))
            local depth     = safe_clamp(P.ex_depth, 1.0, 1200.0, 80.0)
            local slices    = math_floor(safe_clamp(P.ex_slices, 4, 64, 16) + 0.5)
            local light_amt = safe_clamp(P.ex_light, 0.0, 100.0, 55.0) * 0.01
            local bev_amt   = safe_clamp(P.ex_bevel, 0.0, 30.0, 6.0) * 0.01
            local use_ecol  = (P.ex_use_ecol and P.ex_use_ecol ~= 0)
            local edge_col  = math_floor(safe_clamp(P.ex_edge_col, 0, 16777215, 0x1e293b))
            local hw, hh    = w * 0.5, h * 0.5
            local persp     = 1150.0

            local function xform_pt(vx, vy, vz)
                if cam3d then return vx, vy, vz end
                local rx, ry, rz = quat_rot(qw, qx, qy, qz, vx, vy, vz)
                local sc = persp / math_max(120.0, persp + rz)
                return rx * sc, ry * sc, 0.0
            end

            local function make_cap(cz, cap_sc)
                local sc = cap_sc or 1.0
                local p0x, p0y, p0z = xform_pt(-hw * sc, -hh * sc, cz)
                local p1x, p1y, p1z = xform_pt( hw * sc, -hh * sc, cz)
                local p2x, p2y, p2z = xform_pt( hw * sc,  hh * sc, cz)
                local p3x, p3y, p3z = xform_pt(-hw * sc,  hh * sc, cz)
                return {
                    { p0x, p0y, p0z, 0.0, 0.0 },
                    { p1x, p1y, p1z, 1.0, 0.0 },
                    { p2x, p2y, p2z, 1.0, 1.0 },
                    { p3x, p3y, p3z, 0.0, 1.0 }
                }
            end

            local tw = math_min(8192, math_max(w, math_floor(w + pad_px * 2)))
            local th = math_min(8192, math_max(h, math_floor(h + pad_px * 2)))

            local nat = B and B.core() or nil
            local used_native = false
            if method == 0 and nat and raw_type(nat.extrude_3d) == "function" and raw_type(obj.getpixeldata) == "function" then
                local ok_pd, data, pw, ph = pcall(obj.getpixeldata, "object", "rgba")
                if ok_pd and data and raw_type(pw) == "number" and raw_type(ph) == "number" and pw >= 1 and ph >= 1 then
                    _G._AUL2_PIX_PIN = data
                    local ok_e, r1, r2, r3, r4, r5 = pcall(nat.extrude_3d, data, pw, ph, depth, 128.0, 0.0, 100.0, 0.75, 45.0, 0.0, 0.0, -1024.0)
                    _G._AUL2_PIX_PIN = nil
                    data = nil
                    if ok_e and r1 then
                        local qcnt, v_arr, uv_arr, ord_arr
                        if raw_type(r1) == "number" then
                            qcnt, v_arr, uv_arr, ord_arr = r1, r2, r3, r5
                        elseif raw_type(r1) == "table" then
                            qcnt, v_arr, uv_arr, ord_arr = r1.quad_count, r1.verts, r1.uvs, r1.order
                        end
                        if raw_type(qcnt) == "number" and qcnt > 0 and raw_type(v_arr) == "table" and raw_type(uv_arr) == "table" then
                            local max_q = math_min(qcnt, 6000)
                            local inv_pw, inv_ph = 1.0 / pw, 1.0 / ph
                            local side_verts, sv = {}, 0
                            for qi = 1, max_q do
                                local idx = (raw_type(ord_arr) == "table" and ord_arr[qi]) or qi
                                local vb, ub = (idx - 1) * 12, (idx - 1) * 8
                                local x0, y0, z0 = v_arr[vb + 1], v_arr[vb + 2], v_arr[vb + 3]
                                local x1, y1, z1 = v_arr[vb + 4], v_arr[vb + 5], v_arr[vb + 6]
                                local x2, y2, z2 = v_arr[vb + 7], v_arr[vb + 8], v_arr[vb + 9]
                                local x3, y3, z3 = v_arr[vb + 10], v_arr[vb + 11], v_arr[vb + 12]
                                if x0 and x3 then
                                    local rx0, ry0, rz0 = xform_pt(x0, y0, z0)
                                    local rx1, ry1, rz1 = xform_pt(x1, y1, z1)
                                    local rx2, ry2, rz2 = xform_pt(x2, y2, z2)
                                    local rx3, ry3, rz3 = xform_pt(x3, y3, z3)
                                    side_verts[sv + 1] = { rx0, ry0, rz0, safe_clamp((uv_arr[ub + 1] or 0) * inv_pw, 0, 1, 0), safe_clamp((uv_arr[ub + 2] or 0) * inv_ph, 0, 1, 0) }
                                    side_verts[sv + 2] = { rx1, ry1, rz1, safe_clamp((uv_arr[ub + 3] or 0) * inv_pw, 0, 1, 0), safe_clamp((uv_arr[ub + 4] or 0) * inv_ph, 0, 1, 0) }
                                    side_verts[sv + 3] = { rx2, ry2, rz2, safe_clamp((uv_arr[ub + 5] or 0) * inv_pw, 0, 1, 0), safe_clamp((uv_arr[ub + 6] or 0) * inv_ph, 0, 1, 0) }
                                    side_verts[sv + 4] = { rx3, ry3, rz3, safe_clamp((uv_arr[ub + 7] or 0) * inv_pw, 0, 1, 0), safe_clamp((uv_arr[ub + 8] or 0) * inv_ph, 0, 1, 0) }
                                    sv = sv + 4
                                end
                            end
                            local hz = depth * 0.5
                            local fz, bz = -hz, hz
                            if not cam3d then
                                _, _, fz = quat_rot(qw, qx, qy, qz, 0.0, 0.0, -hz)
                                _, _, bz = quat_rot(qw, qx, qy, qz, 0.0, 0.0,  hz)
                            end
                            local z1 = (bz >= fz) and hz or -hz
                            local z2 = (bz >= fz) and -hz or hz
                            local cap_sc = 1.0 - bev_amt * 0.35
                            obj.copybuffer("cache:aul2_p3_ex", "object")
                            if use_ecol and raw_type(obj.effect) == "function" then
                                pcall(obj.effect, "単色化", "強さ", 100, "色", edge_col, "輝度を保持する", 1)
                                obj.copybuffer("cache:aul2_p3_ex_side", "object")
                                obj.copybuffer("object", "cache:aul2_p3_ex")
                            end
                            if not cam3d then
                                obj.setoption("drawtarget", "tempbuffer", tw, th)
                                obj.clearbuffer("tempbuffer", tw, th)
                                obj.copybuffer("object", "cache:aul2_p3_ex")
                            end
                            obj.drawpoly(make_cap(z1, cap_sc), 4, 1.0)
                            if sv >= 4 then
                                if use_ecol then obj.copybuffer("object", "cache:aul2_p3_ex_side") end
                                obj.drawpoly(side_verts, 4, math_max(0.2, 1.0 - light_amt * 0.18))
                                if use_ecol then obj.copybuffer("object", "cache:aul2_p3_ex") end
                            end
                            obj.drawpoly(make_cap(z2, cap_sc), 4, 1.0)
                            if not cam3d then
                                obj.copybuffer("object", "tempbuffer")
                                obj.setoption("drawtarget", "framebuffer")
                            end
                            used_native = true
                        end
                    end
                end
            end

            if not used_native then
                -- Multi-layer Z-stack extrusion (exact Motion::@立体化 stack + bevel + depth shading)
                local stack_v, svn = {}, 0
                local front_v, fvn = {}, 0
                local hz = depth * 0.5
                local dir_z = 1.0
                if not cam3d then
                    _, _, dir_z = quat_rot(qw, qx, qy, qz, 0.0, 0.0, 1.0)
                end
                local s0   = (dir_z >= 0.0) and (slices - 1) or 0
                local s1   = (dir_z >= 0.0) and 0 or (slices - 1)
                local sinc = (dir_z >= 0.0) and -1 or 1
                local inv_s = 1.0 / math_max(slices - 1, 1)
                for i = s0, s1, sinc do
                    local z = -hz + depth * (i * inv_s)
                    local bev = 1.0 - bev_amt * math_abs(z / math_max(hz, 1.0))
                    local bx, by = hw * bev, hh * bev
                    local p0x, p0y, p0z = xform_pt(-bx, -by, z)
                    local p1x, p1y, p1z = xform_pt( bx, -by, z)
                    local p2x, p2y, p2z = xform_pt( bx,  by, z)
                    local p3x, p3y, p3z = xform_pt(-bx,  by, z)
                    if i == s1 then
                        front_v[fvn + 1] = { p0x, p0y, p0z, 0.0, 0.0 }
                        front_v[fvn + 2] = { p1x, p1y, p1z, 1.0, 0.0 }
                        front_v[fvn + 3] = { p2x, p2y, p2z, 1.0, 1.0 }
                        front_v[fvn + 4] = { p3x, p3y, p3z, 0.0, 1.0 }
                        fvn = fvn + 4
                    else
                        stack_v[svn + 1] = { p0x, p0y, p0z, 0.0, 0.0 }
                        stack_v[svn + 2] = { p1x, p1y, p1z, 1.0, 0.0 }
                        stack_v[svn + 3] = { p2x, p2y, p2z, 1.0, 1.0 }
                        stack_v[svn + 4] = { p3x, p3y, p3z, 0.0, 1.0 }
                        svn = svn + 4
                    end
                end
                obj.copybuffer("cache:aul2_p3_ex", "object")
                if use_ecol and raw_type(obj.effect) == "function" then
                    pcall(obj.effect, "単色化", "強さ", 100, "色", edge_col, "輝度を保持する", 1)
                    obj.copybuffer("cache:aul2_p3_ex_side", "object")
                    obj.copybuffer("object", "cache:aul2_p3_ex")
                end
                if not cam3d then
                    obj.setoption("drawtarget", "tempbuffer", tw, th)
                    obj.clearbuffer("tempbuffer", tw, th)
                end
                if svn >= 4 then
                    obj.copybuffer("object", use_ecol and "cache:aul2_p3_ex_side" or "cache:aul2_p3_ex")
                    obj.drawpoly(stack_v, 4, math_max(0.25, 1.0 - light_amt * 0.25))
                end
                if fvn >= 4 then
                    obj.copybuffer("object", "cache:aul2_p3_ex")
                    obj.drawpoly(front_v, 4, 1.0)
                end
                if not cam3d then
                    obj.copybuffer("object", "tempbuffer")
                    obj.setoption("drawtarget", "framebuffer")
                end
            end
        end

        local function run_voxel_expand(w, h, qw, qx, qy, qz, spec_s, fog_d, cam3d, pad_px, sd, lights, overlays, settings)
            local mode_id  = math_floor(safe_clamp(settings.mode, 0, 5, 0))
            local dot_fig  = math_floor(safe_clamp(settings.dot_fig, 0, 4, 0))
            local vox_lw   = safe_clamp(settings.vox_lw, 5.0, 100.0, 22.0) * 0.01
            local vox_fill = (settings.vox_fill and settings.vox_fill ~= 0)
            local shape_id = math_floor(safe_clamp(settings.shape, 0, 5, 0))
            local morph_u  = progress_curve(safe_clamp(settings.morph, 0.0, 100.0, 0.0) * 0.01)
            local req_st   = math_floor(safe_clamp(settings.step, 6, 96, 18))
            local dmap_sl  = math_floor(safe_clamp(settings.dmap_slot, 0, 16, 0))
            local ch_id    = math_floor(safe_clamp(settings.ch, 0, 7, 2))
            local disp_a   = safe_clamp(settings.disp, -600.0, 600.0, 140.0)
            local sc_drv   = safe_clamp(settings.scdrv, -100.0, 200.0, 35.0) * 0.01
            local twx      = safe_clamp(settings.twx, -720.0, 720.0, 0.0) * DEG2RAD
            local twy      = safe_clamp(settings.twy, -720.0, 720.0, 0.0) * DEG2RAD
            local twz      = safe_clamp(settings.twz, -720.0, 720.0, 0.0) * DEG2RAD
            local n_amp    = safe_clamp(settings.noise, 0.0, 400.0, 24.0)
            local delay_u  = safe_clamp(settings.delay, 0.0, 100.0, 0.0) * 0.01
            local f_rad    = safe_clamp(P.p3_frad, 0.0, 1200.0, 0.0)
            local f_str    = safe_clamp(P.p3_fstr, -400.0, 400.0, 120.0)
            local dof_amt  = safe_clamp(P.p3_dof, 0.0, 100.0, 0.0) * 0.01
            local foc_z    = safe_clamp(P.p3_foc, -1000.0, 1000.0, 0.0)
            local line_hw  = safe_clamp(P.p3_lw, 0.3, 10.0, 1.5) * 0.5
            local link_r   = safe_clamp(P.p3_lr, 12.0, 320.0, 68.0)
            local lprog_u  = sat01(safe_clamp(p3_lprog, 0.0, 100.0, 100.0) * 0.01)
            local t_now    = safe_clamp(motion_time, 0.0, 1e6, 0.0)

            if f_rad > 1.0 and raw_type(obj.setanchor) == "function" then
                pcall(obj.setanchor, "p3_fpos", 1, "xyz", "color", 0xf43f5e)
                if sync then sync() end
            end
            local fpx = (raw_type(P.p3_fpos) == "table" and safe_clamp(tonumber(P.p3_fpos[1]), -4000.0, 4000.0, 0.0)) or 0.0
            local fpy = (raw_type(P.p3_fpos) == "table" and safe_clamp(tonumber(P.p3_fpos[2]), -4000.0, 4000.0, 0.0)) or 0.0
            local fpz = (raw_type(P.p3_fpos) == "table" and safe_clamp(tonumber(P.p3_fpos[3]), -4000.0, 4000.0, 0.0)) or 0.0

            local file_set=raw_type(settings.file)=="number" or (raw_type(settings.file)=="string" and settings.file~="")
            local external=file_set and B and B.external_map and B.external_map(obj,settings.file)
            local _pix_pin, ptr, pw, ph = get_rgba_ptr("object")
            if pw <= 0 or ph <= 0 then pw, ph = w, h end

            -- Optional external shared-slot displacement map (DisplacementPoly)
            local _dmap_pin, dptr, dpw, dph = nil, nil, 0, 0
            if external or (not file_set and dmap_sl > 0) then
                local meta = not external and require("aul2box").bus.render_buffer(obj, dmap_sl)
                local cname = external or (meta and meta.name)
                if cname then _dmap_pin, dptr, dpw, dph = get_rgba_ptr(cname) end
                if not (dpw > 0 and dph > 0 and dptr ~= nil) then
                    _dmap_pin, dptr, dpw, dph = nil, nil, 0, 0
                end
            end
            _G._AUL2_PIX_PIN = { _pix_pin, _dmap_pin }

            local step = math_max(req_st, math_max(6, math_ceil(math_sqrt((w * h) / 1400.0))))
            local cols = math_max(2, math_floor((w - 1) / step) + 1)
            local rows = math_max(2, math_floor((h - 1) / step) + 1)
            local hw, hh = w * 0.5, h * 0.5
            local base_rad = math_max(hw, hh)
            local persp = 1150.0
            local sx_r = pw / math_max(w, 1)
            local sy_r = ph / math_max(h, 1)
            local inv_wm1 = 1.0 / math_max(w - 1, 1)
            local inv_hm1 = 1.0 / math_max(h - 1, 1)

            local grid, active, an = {}, {}, 0
            for gy = 0, rows - 1 do
                local py = math_min(h - 1, gy * step)
                local v_uv = py * inv_hm1
                local sy = py * sy_r
                for gx = 0, cols - 1 do
                    local px = math_min(w - 1, gx * step)
                    local u_uv = px * inv_wm1
                    local r, g, b, a = sample_pixel_rgba(ptr, pw, ph, px * sx_r, sy)
                    if a > 0.06 or mode_id == 3 then
                        local id = gy * cols + gx + 1
                        local dr_m, dg_m, db_m, da_m = r, g, b, a
                        if dptr ~= nil then
                            dr_m, dg_m, db_m, da_m = sample_pixel_rgba(dptr, dpw, dph, u_uv * (dpw - 1), v_uv * (dph - 1))
                        end
                        local ch_val = 0.5
                        if ch_id <= 2 then
                            local hu, sa, lu = rgb_to_hsl(dr_m, dg_m, db_m)
                            ch_val = (ch_id == 0) and hu or ((ch_id == 1) and sa or lu)
                        elseif ch_id == 3 then
                            ch_val = da_m
                        elseif ch_id == 4 then
                            ch_val = u_uv
                        elseif ch_id == 5 then
                            ch_val = v_uv
                        elseif ch_id == 6 then
                            local du, dv = u_uv - 0.5, v_uv - 0.5
                            ch_val = sat01(math_sqrt(du * du + dv * dv) * 1.41421356)
                        else
                            ch_val = hash01(id, 3, sd)
                        end

                        local eff_ch = ch_val
                        if delay_u > 1e-4 then
                            eff_ch = sat01(ch_val * (1.0 - delay_u) + (0.5 + 0.5 * math_sin(t_now * 3.0 - ch_val * TWO_PI)) * delay_u)
                        end

                        local vx, vy, vz = px - hw, py - hh, 0.0
                        local nnx, nny, nnz = 0.0, 0.0, -1.0
                        if shape_id > 0 and morph_u > 1e-4 then
                            local tx, ty, tz, tnx, tny, tnz = target_shape_pos(shape_id, u_uv, v_uv, base_rad)
                            vx = vx + (tx - vx) * morph_u
                            vy = vy + (ty - vy) * morph_u
                            vz = vz + (tz - vz) * morph_u
                            nnx = nnx + (tnx - nnx) * morph_u
                            nny = nny + (tny - nny) * morph_u
                            nnz = nnz + (tnz - nnz) * morph_u
                            local nl = math_sqrt(nnx * nnx + nny * nny + nnz * nnz) + 1e-5
                            nnx, nny, nnz = nnx / nl, nny / nl, nnz / nl
                        end

                        local d_off = (eff_ch - 0.5) * disp_a
                        vx = vx + nnx * d_off
                        vy = vy + nny * d_off
                        vz = vz + nnz * d_off

                        if n_amp > 0.1 then
                            local cx, cy, cz
                            if B and raw_type(B.curl_3d) == "function" then
                                cx, cy, cz = B.curl_3d(vx * 0.009, vy * 0.009, vz * 0.009 + t_now * 0.6, sd)
                            else
                                cx = math_sin(vy * 0.025 + t_now + sd)
                                cy = math_cos(vx * 0.025 - t_now + sd)
                                cz = math_sin((vx + vy) * 0.02 + t_now)
                            end
                            vx = vx + cx * n_amp
                            vy = vy + cy * n_amp
                            vz = vz + cz * n_amp
                        end

                        if math_abs(twx) > 1e-4 then
                            local a_t = (vx / math_max(w, 1.0)) * twx
                            local c_t, s_t = math_cos(a_t), math_sin(a_t)
                            vy, vz = vy * c_t - vz * s_t, vy * s_t + vz * c_t
                        end
                        if math_abs(twy) > 1e-4 then
                            local a_t = (vy / math_max(h, 1.0)) * twy
                            local c_t, s_t = math_cos(a_t), math_sin(a_t)
                            vx, vz = vx * c_t - vz * s_t, vx * s_t + vz * c_t
                        end
                        if math_abs(twz) > 1e-4 then
                            local a_t = (vz / math_max(base_rad, 1.0)) * twz
                            local c_t, s_t = math_cos(a_t), math_sin(a_t)
                            vx, vy = vx * c_t - vy * s_t, vx * s_t + vy * c_t
                        end

                        if f_rad > 1.0 and math_abs(f_str) > 0.1 then
                            local dx, dy, dz = vx - fpx, vy - fpy, vz - fpz
                            local d = math_sqrt(dx * dx + dy * dy + dz * dz) + 1e-4
                            if d < f_rad then
                                local fall = smoothstep01(1.0 - d / f_rad)
                                vx = vx + (dx / d) * f_str * fall
                                vy = vy + (dy / d) * f_str * fall
                                vz = vz + (dz / d) * f_str * fall
                            end
                        end

                        local rx, ry, rz = vx, vy, vz
                        local rnx, rny, rnz = nnx, nny, nnz
                        if not cam3d then
                            rx, ry, rz = quat_rot(qw, qx, qy, qz, vx, vy, vz)
                            rnx, rny, rnz = quat_rot(qw, qx, qy, qz, nnx, nny, nnz)
                        end

                        local psc = cam3d and 1.0 or (persp / math_max(120.0, persp + rz))
                        local fog_f = (fog_d > 1.0 and rz > 0.0) and sat01(1.0 - rz / fog_d) or 1.0
                        local dof_blur = (dof_amt > 1e-4) and sat01(math_abs(rz - foc_z) / 550.0) * dof_amt or 0.0
                        local dof_a = 1.0 - dof_blur * 0.62
                        local base_sc = math_max(0.15, 1.0 + (eff_ch - 0.5) * sc_drv)
                        local sc_cell = (mode_id == 0) and (base_sc * (1.0 + dof_blur * 0.24)) or (base_sc * (1.0 + dof_blur * 1.15))

                        local node = {
                            x = cam3d and rx or (rx * psc),
                            y = cam3d and ry or (ry * psc),
                            z = cam3d and rz or 0.0,
                            rz = rz, wx = rx, wy = ry, wz = rz,
                            nx = rnx, ny = rny, nz = rnz,
                            u = u_uv, v = v_uv, psc = psc, sc = sc_cell, ch = eff_ch,
                            r = r, g = g, b = b, a = sat01(a * fog_f * dof_a)
                        }
                        grid[id] = node
                        if a > 0.06 then
                            an = an + 1
                            active[an] = node
                        end
                    end
                end
            end
            _pix_pin, ptr, _dmap_pin, dptr, _G._AUL2_PIX_PIN = nil, nil, nil, nil, nil

            local tw = math_min(8192, math_max(w, math_floor(w + pad_px * 2)))
            local th = math_min(8192, math_max(h, math_floor(h + pad_px * 2)))
            if not cam3d then
                if mode_id == 3 then obj.copybuffer("cache:aul2_p3_tex", "object") end
                obj.setoption("drawtarget", "tempbuffer", tw, th)
                obj.clearbuffer("tempbuffer", tw, th)
            end

            if mode_id == 3 then
                if not cam3d then obj.copybuffer("object", "cache:aul2_p3_tex") end
                local tverts, tvn = {}, 0
                for gy = 0, rows - 2 do
                    for gx = 0, cols - 2 do
                        local n00 = grid[gy * cols + gx + 1]
                        local n10 = grid[gy * cols + (gx + 1) + 1]
                        local n11 = grid[(gy + 1) * cols + (gx + 1) + 1]
                        local n01 = grid[(gy + 1) * cols + gx + 1]
                        if n00 and n10 and n11 and n01 then
                            tverts[tvn + 1] = { n00.x, n00.y, n00.z, n00.u, n00.v }
                            tverts[tvn + 2] = { n10.x, n10.y, n10.z, n10.u, n10.v }
                            tverts[tvn + 3] = { n11.x, n11.y, n11.z, n11.u, n11.v }
                            tverts[tvn + 4] = { n01.x, n01.y, n01.z, n01.u, n01.v }
                            tvn = tvn + 4
                        end
                    end
                end
                if tvn >= 4 then obj.drawpoly(tverts, 4, 1.0) elseif cam3d then obj.alpha = 0.0 end
            elseif mode_id == 1 then
                local tris, tn = {}, 0
                local fverts, fvn = {}, 0
                for gy = 0, rows - 2 do
                    for gx = 0, cols - 2 do
                        local n00 = grid[gy * cols + gx + 1]
                        local n10 = grid[gy * cols + (gx + 1) + 1]
                        local n11 = grid[(gy + 1) * cols + (gx + 1) + 1]
                        local n01 = grid[(gy + 1) * cols + gx + 1]
                        if n00 and n10 and n11 and n01 then
                            local pair = { { n00, n10, n11 }, { n00, n11, n01 } }
                            for pi = 1, 2 do
                                local a, b, c = pair[pi][1], pair[pi][2], pair[pi][3]
                                local e1x, e1y, e1z = b.wx - a.wx, b.wy - a.wy, b.wz - a.wz
                                local e2x, e2y, e2z = c.wx - a.wx, c.wy - a.wy, c.wz - a.wz
                                local fnx = e1y * e2z - e1z * e2y
                                local fny = e1z * e2x - e1x * e2z
                                local fnz = e1x * e2y - e1y * e2x
                                local fl = math_sqrt(fnx * fnx + fny * fny + fnz * fnz) + 1e-6
                                fnx, fny, fnz = fnx / fl, fny / fl, fnz / fl
                                local mr = (a.r + b.r + c.r) / 3.0
                                local mg = (a.g + b.g + c.g) / 3.0
                                local mb = (a.b + b.b + c.b) / 3.0
                                local ma = (a.a + b.a + c.a) / 3.0
                                local lr_c, lg_c, lb_c = blinn_phong_multi(mr, mg, mb, fnx, fny, fnz, lights, spec_s)
                                tn = tn + 1
                                tris[tn] = { z = (a.rz + b.rz + c.rz) / 3.0, a = a, b = b, c = c, r = lr_c, g = lg_c, b_c = lb_c, al = ma }
                            end
                        end
                    end
                end
                if not cam3d and tn > 1 then tbl_sort(tris, sort_desc_z) end
                for i = 1, tn do
                    local tr = tris[i]
                    fvn = push_tri_col(fverts, fvn,
                        tr.a.x, tr.a.y, tr.a.z, tr.b.x, tr.b.y, tr.b.z, tr.c.x, tr.c.y, tr.c.z,
                        tr.r, tr.g, tr.b_c, tr.al)
                end
                if fvn >= 3 then obj.drawpoly(fverts, 3, 1.0) elseif cam3d then obj.alpha = 0.0 end
            elseif mode_id == 2 then
                local lverts, ln = {}, 0
                local face_alpha = safe_clamp(P.p3_fill,0,100,0) * .01
                if face_alpha==0 then face_alpha=.35 end
                if P.p3_surface==0 then face_alpha=0 end
                local show_edges = P.p3_edges and P.p3_edges ~= 0
                local show_nodes = P.p3_nodes and P.p3_nodes ~= 0
                local face_count = 0
                if (show_edges or face_alpha>0) and lprog_u>1e-4 then
                    local faces = B.plexus_graph(face_alpha * lprog_u)
                    local edge_index = 0
                    B.getcolor.nearby(active,an,link_r,4,nil,function(a,b,f,i,j)
                        if faces then faces.link(i,j,f) end
                        if not show_edges then return end
                        edge_index = edge_index+1
                        local t = sat01((lprog_u - (edge_index % 41)/41 * .45) / .55)
                        if t>1e-3 then
                            ln = push_line_quad(lverts,ln,a.x,a.y,a.z,
                                a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t,
                                line_hw*a.psc,(a.r+b.r)*.5,(a.g+b.g)*.5,(a.b+b.b)*.5,math_min(a.a,b.a)*f*.78)
                        end
                    end)
                    if faces then
                        face_count = faces.draw(obj,function(i)
                            local v = active[i]
                            return v.x,v.y,v.z,v.r,v.g,v.b,v.a
                        end)
                    end
                end
                for i = 1, show_nodes and an or 0 do
                    local nd = active[i]
                    local rr = math_max(0.8, step * 0.22 * nd.sc * nd.psc)
                    local pr, pg, pb = nd.r * nd.a, nd.g * nd.a, nd.b * nd.a
                    lverts[ln + 1] = { nd.x - rr, nd.y - rr, nd.z, pr, pg, pb, nd.a }
                    lverts[ln + 2] = { nd.x + rr, nd.y - rr, nd.z, pr, pg, pb, nd.a }
                    lverts[ln + 3] = { nd.x + rr, nd.y + rr, nd.z, pr, pg, pb, nd.a }
                    lverts[ln + 4] = { nd.x - rr, nd.y + rr, nd.z, pr, pg, pb, nd.a }
                    ln = ln + 4
                end
                if ln >= 4 then obj.drawpoly(lverts, 4, 1.0) elseif cam3d and face_count==0 then obj.alpha = 0.0 end
            elseif mode_id == 4 then
                if overlays then B.getcolor.overlay(obj,grid,cols,rows,overlays) end
                -- Mode 4: Figure Dots (円/四角/菱/星/枠線 — [93] GetColor-V2R / [テツ] @ドット化)
                if not cam3d and an > 1 then tbl_sort(active, sort_desc_rz) end
                local dverts, dvn = {}, 0
                local is_tri = (dot_fig == 0 or dot_fig == 3)
                for i = 1, (P.p3_nodes and P.p3_nodes~=0) and an or 0 do
                    local nd = active[i]
                    local rad = math_max(1.0, step * 0.44 * nd.sc * nd.psc)
                    local lr_c, lg_c, lb_c = blinn_phong_multi(nd.r, nd.g, nd.b, nd.nx, nd.ny, nd.nz, lights, spec_s * 0.5)
                    local pr, pg, pb, na = lr_c * nd.a, lg_c * nd.a, lb_c * nd.a, nd.a
                    if dot_fig == 0 then
                        local segs = 10
                        for s = 0, segs - 1 do
                            local a0, a1 = (s / segs) * TWO_PI, ((s + 1) / segs) * TWO_PI
                            dverts[dvn + 1] = { nd.x, nd.y, nd.z, pr, pg, pb, na }
                            dverts[dvn + 2] = { nd.x + math_cos(a0) * rad, nd.y + math_sin(a0) * rad, nd.z, pr, pg, pb, na }
                            dverts[dvn + 3] = { nd.x + math_cos(a1) * rad, nd.y + math_sin(a1) * rad, nd.z, pr, pg, pb, na }
                            dvn = dvn + 3
                        end
                    elseif dot_fig == 1 then
                        dverts[dvn + 1] = { nd.x - rad, nd.y - rad, nd.z, pr, pg, pb, na }
                        dverts[dvn + 2] = { nd.x + rad, nd.y - rad, nd.z, pr, pg, pb, na }
                        dverts[dvn + 3] = { nd.x + rad, nd.y + rad, nd.z, pr, pg, pb, na }
                        dverts[dvn + 4] = { nd.x - rad, nd.y + rad, nd.z, pr, pg, pb, na }
                        dvn = dvn + 4
                    elseif dot_fig == 2 then
                        local rr = rad * 1.25
                        dverts[dvn + 1] = { nd.x, nd.y - rr, nd.z, pr, pg, pb, na }
                        dverts[dvn + 2] = { nd.x + rr, nd.y, nd.z, pr, pg, pb, na }
                        dverts[dvn + 3] = { nd.x, nd.y + rr, nd.z, pr, pg, pb, na }
                        dverts[dvn + 4] = { nd.x - rr, nd.y, nd.z, pr, pg, pb, na }
                        dvn = dvn + 4
                    elseif dot_fig == 3 then
                        local r_out, r_in = rad * 1.22, rad * 0.48
                        for s = 0, 9 do
                            local a0 = (s / 10.0) * TWO_PI - math_pi * 0.5
                            local a1 = ((s + 1) / 10.0) * TWO_PI - math_pi * 0.5
                            local r0 = (s % 2 == 0) and r_out or r_in
                            local r1 = (s % 2 == 0) and r_in or r_out
                            dverts[dvn + 1] = { nd.x, nd.y, nd.z, pr, pg, pb, na }
                            dverts[dvn + 2] = { nd.x + math_cos(a0) * r0, nd.y + math_sin(a0) * r0, nd.z, pr, pg, pb, na }
                            dverts[dvn + 3] = { nd.x + math_cos(a1) * r1, nd.y + math_sin(a1) * r1, nd.z, pr, pg, pb, na }
                            dvn = dvn + 3
                        end
                    else
                        -- Hollow square outline frame (枠線)
                        local ir = rad * 0.62
                        local x0, x1, y0, y1 = nd.x - rad, nd.x + rad, nd.y - rad, nd.y + rad
                        local ix0, ix1, iy0, iy1 = nd.x - ir, nd.x + ir, nd.y - ir, nd.y + ir
                        dverts[dvn+1]={x0,y0,nd.z,pr,pg,pb,na}; dverts[dvn+2]={x1,y0,nd.z,pr,pg,pb,na}; dverts[dvn+3]={ix1,iy0,nd.z,pr,pg,pb,na}; dverts[dvn+4]={ix0,iy0,nd.z,pr,pg,pb,na}
                        dverts[dvn+5]={x1,y0,nd.z,pr,pg,pb,na}; dverts[dvn+6]={x1,y1,nd.z,pr,pg,pb,na}; dverts[dvn+7]={ix1,iy1,nd.z,pr,pg,pb,na}; dverts[dvn+8]={ix1,iy0,nd.z,pr,pg,pb,na}
                        dverts[dvn+9]={x1,y1,nd.z,pr,pg,pb,na}; dverts[dvn+10]={x0,y1,nd.z,pr,pg,pb,na}; dverts[dvn+11]={ix0,iy1,nd.z,pr,pg,pb,na}; dverts[dvn+12]={ix1,iy1,nd.z,pr,pg,pb,na}
                        dverts[dvn+13]={x0,y1,nd.z,pr,pg,pb,na}; dverts[dvn+14]={x0,y0,nd.z,pr,pg,pb,na}; dverts[dvn+15]={ix0,iy0,nd.z,pr,pg,pb,na}; dverts[dvn+16]={ix0,iy1,nd.z,pr,pg,pb,na}
                        dvn = dvn + 16
                    end
                end
                local vstride = is_tri and 3 or 4
                if dvn >= vstride then obj.drawpoly(dverts, vstride, 1.0) elseif cam3d and not (overlays and (overlays.line or overlays.poly)) then obj.alpha = 0.0 end
            elseif mode_id == 5 then
                -- Mode 5: Hollow-Frame Voxels ([テツ] @立方体ドット化 — 12-edge wireframe/framed 3D cubes + optional filled sides)
                if not cam3d and an > 1 then tbl_sort(active, sort_desc_rz) end
                local axx, axy, axz = 1.0, 0.0, 0.0
                local ayx, ayy, ayz = 0.0, 1.0, 0.0
                local azx, azy, azz = 0.0, 0.0, 1.0
                if not cam3d then
                    axx, axy, axz = quat_rot(qw, qx, qy, qz, 1.0, 0.0, 0.0)
                    ayx, ayy, ayz = quat_rot(qw, qx, qy, qz, 0.0, 1.0, 0.0)
                    azx, azy, azz = quat_rot(qw, qx, qy, qz, 0.0, 0.0, 1.0)
                end
                local fnx = { -azx,  azx,  axx, -axx, -ayx,  ayx }
                local fny = { -azy,  azy,  axy, -axy, -ayy,  ayy }
                local fnz = { -azz,  azz,  axz, -axz, -ayz,  ayz }
                local EDGES_C = { 1,2, 2,3, 3,4, 4,1, 5,6, 6,7, 7,8, 8,5, 1,5, 2,6, 3,7, 4,8 }
                local qverts, qn = {}, 0
                local px_c, py_c, pz_c = {}, {}, {}
                local depth_boost = math_min(2.2, 0.90 + math_abs(disp_a) / 480.0)
                for i = 1, an do
                    local nd = active[i]
                    local cx, cy, cz = nd.wx, nd.wy, nd.wz
                    if cam3d or cz + persp > 80.0 then
                        local hs = math_max(1.2, step * 0.46 * nd.sc)
                        local hsz = hs * (0.85 + 0.45 * math_abs((nd.ch or 0.5) - 0.5) * depth_boost)
                        local exx, exy, exz = axx * hs,  axy * hs,  axz * hs
                        local eyx, eyy, eyz = ayx * hs,  ayy * hs,  ayz * hs
                        local ezx, ezy, ezz = azx * hsz, azy * hsz, azz * hsz
                        local c = {
                            cx-exx-eyx-ezx, cy-exy-eyy-ezy, cz-exz-eyz-ezz,
                            cx+exx-eyx-ezx, cy+exy-eyy-ezy, cz+exz-eyz-ezz,
                            cx+exx+eyx-ezx, cy+exy+eyy-ezy, cz+exz+eyz-ezz,
                            cx-exx+eyx-ezx, cy-exy+eyy-ezy, cz-exz+eyz-ezz,
                            cx-exx-eyx+ezx, cy-exy-eyy+ezy, cz-exz-eyz+ezz,
                            cx+exx-eyx+ezx, cy+exy-eyy+ezy, cz+exz-eyz+ezz,
                            cx+exx+eyx+ezx, cy+exy+eyy+ezy, cz+exz+eyz+ezz,
                            cx-exx+eyx+ezx, cy-exy+eyy+ezy, cz-exz+eyz+ezz,
                        }
                        for k = 1, 8 do
                            local b = (k - 1) * 3
                            if cam3d then
                                px_c[k], py_c[k], pz_c[k] = c[b+1], c[b+2], c[b+3]
                            else
                                local sck = persp / math_max(80.0, persp + c[b+3])
                                px_c[k], py_c[k], pz_c[k] = c[b+1] * sck, c[b+2] * sck, 0.0
                            end
                        end
                        if vox_fill then
                            for f = 3, 6 do
                                local lr_c, lg_c, lb_c = blinn_phong_cube_multi(nd.r, nd.g, nd.b, fnx[f], fny[f], fnz[f], lights, spec_s)
                                local fa = nd.a * 0.45
                                local pr, pg, pb = lr_c * fa, lg_c * fa, lb_c * fa
                                local k0, k1, k2, k3 = F_I0[f], F_I1[f], F_I2[f], F_I3[f]
                                qverts[qn+1]={px_c[k0],py_c[k0],pz_c[k0],pr,pg,pb,fa}
                                qverts[qn+2]={px_c[k1],py_c[k1],pz_c[k1],pr,pg,pb,fa}
                                qverts[qn+3]={px_c[k2],py_c[k2],pz_c[k2],pr,pg,pb,fa}
                                qverts[qn+4]={px_c[k3],py_c[k3],pz_c[k3],pr,pg,pb,fa}
                                qn = qn + 4
                            end
                        end
                        local hw_e = math_max(0.5, hs * vox_lw * 0.35 * nd.psc)
                        for ei = 1, 24, 2 do
                            local k0, k1 = EDGES_C[ei], EDGES_C[ei+1]
                            qn = push_line_quad(qverts, qn, px_c[k0], py_c[k0], pz_c[k0], px_c[k1], py_c[k1], pz_c[k1], hw_e, nd.r, nd.g, nd.b, nd.a)
                        end
                    end
                end
                if qn >= 4 then obj.drawpoly(qverts, 4, 1.0) elseif cam3d then obj.alpha = 0.0 end
            else
                -- Mode 0: True 6-face Blinn-Phong Multi-Light lit 3D voxel cubes
                if not cam3d and an > 1 then
                    tbl_sort(active, sort_desc_rz)
                end
                local axx, axy, axz = 1.0, 0.0, 0.0
                local ayx, ayy, ayz = 0.0, 1.0, 0.0
                local azx, azy, azz = 0.0, 0.0, 1.0
                if not cam3d then
                    axx, axy, axz = quat_rot(qw, qx, qy, qz, 1.0, 0.0, 0.0)
                    ayx, ayy, ayz = quat_rot(qw, qx, qy, qz, 0.0, 1.0, 0.0)
                    azx, azy, azz = quat_rot(qw, qx, qy, qz, 0.0, 0.0, 1.0)
                end
                local fnx = { -azx,  azx,  axx, -axx, -ayx,  ayx }
                local fny = { -azy,  azy,  axy, -axy, -ayy,  ayy }
                local fnz = { -azz,  azz,  axz, -axz, -ayz,  ayz }
                local f_dr, f_dg, f_db, f_sr, f_sg, f_sb = {}, {}, {}, {}, {}, {}
                for f = 1, 6 do
                    local nx, ny, nz = fnx[f], fny[f], fnz[f]
                    local hemi = 0.22 + 0.16 * (0.5 - 0.5 * ny)
                    local rim = 1.0 - math_min(1.0, math_abs(nz))
                    local rim_s = rim * rim * 0.15 * (0.35 + 0.65 * spec_s)
                    local dr, dg, db = hemi, hemi, hemi
                    local sr, sg, sb = rim_s, rim_s, rim_s
                    for li = 1, #lights do
                        local lt = lights[li]
                        local ndl = nx * lt.lx + ny * lt.ly + nz * lt.lz
                        local diff_l = (ndl > 0.0) and ndl or 0.0
                        local wrap = math_max(0.0, (ndl + 0.35) / 1.35) * 0.14
                        local ndh = nx * lt.hx + ny * lt.hy + nz * lt.hz
                        local sp = (ndh > 0.0) and ((ndh ^ 24.0) * spec_s * 0.60 * lt.inten) or 0.0
                        local df = (wrap + 0.80 * diff_l) * lt.inten
                        dr = dr + df * lt.r; dg = dg + df * lt.g; db = db + df * lt.b
                        sr = sr + sp * lt.r; sg = sg + sp * lt.g; sb = sb + sp * lt.b
                    end
                    f_dr[f], f_dg[f], f_db[f] = dr, dg, db
                    f_sr[f], f_sg[f], f_sb[f] = sr, sg, sb
                end
                local qverts, qn = {}, 0
                local px_c, py_c, pz_c = {}, {}, {}
                local vis_f, vis_z = {}, {}
                local off_x, off_y, off_z = {}, {}, {}
                local prev_cull = nil
                if cam3d and raw_type(obj.getoption) == "function" then
                    prev_cull = obj.getoption("culling")
                    obj.setoption("culling", 1)
                end
                local depth_boost = math_min(2.2, 0.90 + math_abs(disp_a) / 480.0)
                for i = 1, an do
                    local nd = active[i]
                    local cx, cy, cz = nd.wx, nd.wy, nd.wz
                    local hs = math_max(1.2, step * 0.47 * nd.sc)
                    local hsz = hs * (0.85 + 0.45 * math_abs((nd.ch or 0.5) - 0.5) * depth_boost)
                    local exx, exy, exz = axx * hs,  axy * hs,  axz * hs
                    local eyx, eyy, eyz = ayx * hs,  ayy * hs,  ayz * hs
                    local ezx, ezy, ezz = azx * hsz, azy * hsz, azz * hsz

                    local c1x, c1y, c1z = cx - exx - eyx - ezx, cy - exy - eyy - ezy, cz - exz - eyz - ezz
                    local c2x, c2y, c2z = cx + exx - eyx - ezx, cy + exy - eyy - ezy, cz + exz - eyz - ezz
                    local c3x, c3y, c3z = cx + exx + eyx - ezx, cy + exy + eyy - ezy, cz + exz + eyz - ezz
                    local c4x, c4y, c4z = cx - exx + eyx - ezx, cy - exy + eyy - ezy, cz - exz + eyz - ezz
                    local c5x, c5y, c5z = cx - exx - eyx + ezx, cy - exy - eyy + ezy, cz - exz - eyz + ezz
                    local c6x, c6y, c6z = cx + exx - eyx + ezx, cy + exy - eyy + ezy, cz + exz - eyz + ezz
                    local c7x, c7y, c7z = cx + exx + eyx + ezx, cy + exy + eyy + ezy, cz + exz + eyz + ezz
                    local c8x, c8y, c8z = cx - exx + eyx + ezx, cy - exy + eyy + ezy, cz - exz + eyz + ezz

                    if cam3d then
                        px_c[1], py_c[1], pz_c[1] = c1x, c1y, c1z
                        px_c[2], py_c[2], pz_c[2] = c2x, c2y, c2z
                        px_c[3], py_c[3], pz_c[3] = c3x, c3y, c3z
                        px_c[4], py_c[4], pz_c[4] = c4x, c4y, c4z
                        px_c[5], py_c[5], pz_c[5] = c5x, c5y, c5z
                        px_c[6], py_c[6], pz_c[6] = c6x, c6y, c6z
                        px_c[7], py_c[7], pz_c[7] = c7x, c7y, c7z
                        px_c[8], py_c[8], pz_c[8] = c8x, c8y, c8z
                        for f = 1, 6 do
                            local lr_c, lg_c, lb_c = blinn_phong_cube_multi(nd.r, nd.g, nd.b, fnx[f], fny[f], fnz[f], lights, spec_s)
                            local pr, pg, pb = lr_c * nd.a, lg_c * nd.a, lb_c * nd.a
                            local k0, k1, k2, k3 = F_I0[f], F_I1[f], F_I2[f], F_I3[f]
                            qverts[qn + 1] = { px_c[k0], py_c[k0], pz_c[k0], pr, pg, pb, nd.a }
                            qverts[qn + 2] = { px_c[k1], py_c[k1], pz_c[k1], pr, pg, pb, nd.a }
                            qverts[qn + 3] = { px_c[k2], py_c[k2], pz_c[k2], pr, pg, pb, nd.a }
                            qverts[qn + 4] = { px_c[k3], py_c[k3], pz_c[k3], pr, pg, pb, nd.a }
                            qn = qn + 4
                        end
                    elseif cz + persp > 80.0 then
                        local s1 = persp / math_max(80.0, persp + c1z)
                        local s2 = persp / math_max(80.0, persp + c2z)
                        local s3 = persp / math_max(80.0, persp + c3z)
                        local s4 = persp / math_max(80.0, persp + c4z)
                        local s5 = persp / math_max(80.0, persp + c5z)
                        local s6 = persp / math_max(80.0, persp + c6z)
                        local s7 = persp / math_max(80.0, persp + c7z)
                        local s8 = persp / math_max(80.0, persp + c8z)
                        px_c[1], py_c[1] = c1x * s1, c1y * s1
                        px_c[2], py_c[2] = c2x * s2, c2y * s2
                        px_c[3], py_c[3] = c3x * s3, c3y * s3
                        px_c[4], py_c[4] = c4x * s4, c4y * s4
                        px_c[5], py_c[5] = c5x * s5, c5y * s5
                        px_c[6], py_c[6] = c6x * s6, c6y * s6
                        px_c[7], py_c[7] = c7x * s7, c7y * s7
                        px_c[8], py_c[8] = c8x * s8, c8y * s8

                        off_x[1], off_x[2], off_x[3], off_x[4], off_x[5], off_x[6] = -ezx, ezx, exx, -exx, -eyx, eyx
                        off_y[1], off_y[2], off_y[3], off_y[4], off_y[5], off_y[6] = -ezy, ezy, exy, -exy, -eyy, eyy
                        off_z[1], off_z[2], off_z[3], off_z[4], off_z[5], off_z[6] = -ezz, ezz, exz, -exz, -eyz, eyz

                        local vc = 0
                        for f = 1, 6 do
                            local fcx = cx + off_x[f]
                            local fcy = cy + off_y[f]
                            local fcz = cz + off_z[f]
                            if fnx[f] * fcx + fny[f] * fcy + fnz[f] * (fcz + persp) < 0.0 then
                                vc = vc + 1
                                vis_f[vc] = f
                                vis_z[vc] = fcz
                            end
                        end
                        if vc == 2 and vis_z[1] < vis_z[2] then
                            vis_f[1], vis_f[2] = vis_f[2], vis_f[1]
                            vis_z[1], vis_z[2] = vis_z[2], vis_z[1]
                        elseif vc == 3 then
                            if vis_z[1] < vis_z[2] then vis_f[1], vis_f[2] = vis_f[2], vis_f[1]; vis_z[1], vis_z[2] = vis_z[2], vis_z[1] end
                            if vis_z[2] < vis_z[3] then vis_f[2], vis_f[3] = vis_f[3], vis_f[2]; vis_z[2], vis_z[3] = vis_z[3], vis_z[2] end
                            if vis_z[1] < vis_z[2] then vis_f[1], vis_f[2] = vis_f[2], vis_f[1]; vis_z[1], vis_z[2] = vis_z[2], vis_z[1] end
                        end
                        local na = nd.a
                        for vi = 1, vc do
                            local f = vis_f[vi]
                            local lr_c = sat01(nd.r * f_dr[f] + f_sr[f])
                            local lg_c = sat01(nd.g * f_dg[f] + f_sg[f])
                            local lb_c = sat01(nd.b * f_db[f] + f_sb[f])
                            local pr, pg, pb = lr_c * na, lg_c * na, lb_c * na
                            local k0, k1, k2, k3 = F_I0[f], F_I1[f], F_I2[f], F_I3[f]
                            qverts[qn + 1] = { px_c[k0], py_c[k0], 0.0, pr, pg, pb, na }
                            qverts[qn + 2] = { px_c[k1], py_c[k1], 0.0, pr, pg, pb, na }
                            qverts[qn + 3] = { px_c[k2], py_c[k2], 0.0, pr, pg, pb, na }
                            qverts[qn + 4] = { px_c[k3], py_c[k3], 0.0, pr, pg, pb, na }
                            qn = qn + 4
                        end
                    end
                end
                if qn >= 4 then obj.drawpoly(qverts, 4, 1.0) elseif cam3d then obj.alpha = 0.0 end
                if prev_cull ~= nil then obj.setoption("culling", prev_cull) end
            end

            if not cam3d then
                obj.copybuffer("object", "tempbuffer")
                obj.setoption("drawtarget", "framebuffer")
            end
        end

        local qw, qx, qy, qz = quat_from_euler(
            safe_clamp(P.p3_rx, -1440.0, 1440.0, 22.0) * DEG2RAD,
            safe_clamp(P.p3_ry, -1440.0, 1440.0, -24.0) * DEG2RAD,
            safe_clamp(P.p3_rz, -1440.0, 1440.0, 0.0) * DEG2RAD)
        local spec_s = safe_clamp(P.p3_spec, 0.0, 200.0, 65.0) * 0.01
        local fog_d  = safe_clamp(P.p3_fog, 0.0, 4000.0, 1400.0)
        local cam3d  = (safe_clamp(P.p3_cam3d, 0, 1, 0) >= 0.5)
        local pad_px = math_floor(safe_clamp(P.p3_pad, 0, 800, 180))
        local sd     = math_floor(safe_clamp(P.p3_seed, 1, 999999, 808))

        if preset == 1 then
            run_shatter_3d(w, h, qw, qx, qy, qz, spec_s, fog_d, cam3d, pad_px, sd, lights)
        elseif preset == 2 then
            run_retro_25d(w, h, qw, qx, qy, qz, fog_d, cam3d, pad_px, lights)
        elseif preset == 3 then
            run_extrude_stack(w, h, qw, qx, qy, qz, cam3d, pad_px)
        else
            run_voxel_expand(w, h, qw, qx, qy, qz, spec_s, fog_d, cam3d, pad_px, sd, lights, overlays, options)
        end
    end

    local math_floor,math_sqrt = math.floor,math.sqrt
    local w, h = obj.w, obj.h
    if not w or not h then w,h=obj.getpixel() end
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and h >= 1) then return end
    w = math_floor(safe_clamp(w, 1, 8192, 1))
    h = math_floor(safe_clamp(h, 1, 8192, 1))

    local preset = math_floor(safe_clamp(P.p3_preset, 0, 4, 4))
    if preset==0 and P.p3_mode==3 and P.p3_sph==1 then
        -- Preserve the old 28x28 boundary, including quantized center offsets.
        (function()
            local d=math.pi/(28*safe_clamp(P.p3_curv,10,500,10)*.1)
            local cx=math.floor(14*safe_clamp(P.p3_sx,-100,100,0)*.01)-14
            local cy=math.floor(14*safe_clamp(P.p3_sy,-100,100,0)*.01)-14
            local radius=w/(28*math.sin(2*d))
            local flip=P.p3_flip==1
            local pts,quads={},{}
            for j=0,28 do
                local r=radius*math.cos(d*(j+cy))
                local y=-radius*math.sin(d*(j+cy))
                for i=0,28 do
                    local t=2*d*(i+cx)
                    pts[#pts+1]={r*math.sin(t),y,radius-r*math.cos(t),flip and 1-i/28 or i/28,1-j/28}
                    if i>0 and j>0 then
                        local n=#pts
                        quads[#quads+1]=pts[n-30]
                        quads[#quads+1]=pts[n-29]
                        quads[#quads+1]=pts[n]
                        quads[#quads+1]=pts[n-1]
                    end
                end
            end
            if flip then obj.ry=180 end
            obj.drawpoly(quads,4)
        end)()
        return
    end
    if preset==0 and P.p3_mode==4 and P.p3_tiling==1 then
        (function()
            -- Use the actual input buffer after any preceding crop or padding.
            local bw,bh=obj.getpixel()
            local w,h=safe_clamp(bw,1,8192,w),safe_clamp(bh,1,8192,h)
            local s=math.min(w,h,safe_clamp(P.p3_tile,5,2000,50))
            local stagger,hex=P.p3_stagger==1,P.p3_hex==1
            local dx=hex and 1.5 or safe_clamp(P.p3_pitchx,.1,10,1)
            local dy=(stagger and math.sin(math.rad(60)) or 1)*safe_clamp(P.p3_pitchy,.1,10,1)
            if hex then dy=math.max(.05,dy-math.cos(math.rad(30))*.5) end
            local drawscale=safe_clamp(P.p3_drawscale,0,500,100)*.01
            local function sample(flush)
                local nx,ny=math.floor(w/s/2/dx)+2,math.floor(h/s/2/dy)+2
                local points={}
                for j=-ny,ny do
                    local y=(j*dy+.5)*s
                    local shift=stagger and (.5*j)%2 or 0
                    if y>=-h/2 and y<h/2 then
                        for i=-nx,nx do
                            local x=(i+shift)*s*dx+s*.5
                            if x>=-w/2 and x<w/2 then
                                local c,a=obj.getpixel(math.floor(x+w/2),math.floor(y+h/2),"col")
                                if type(a)=="number" and (P.p3_neg==1 and a<1 or P.p3_neg~=1 and a>0) then
                                    if flush and #points==8192 then
                                        if not flush(points) then return nil end
                                        points={}
                                    elseif not flush and #points>=32768 then return nil end
                                    points[#points+1]={x,y,P.p3_src==1 and c or P.p3_tcolor}
                                end
                            end
                        end
                    end
                end
                return points
            end
            -- Sparse masks can contain many empty cells. Preserve their requested
            -- pitch when the drawn figures fit, and bound the number of reads.
            local function candidates()
                return math.ceil(w/(s*dx))*math.ceil(h/(s*dy))
            end
            local exact=P.p3_fixed==1
            local points
            if not exact then
                points=candidates()<=131072 and sample()
                if not points then
                    s=math.max(s,math.sqrt(w*h/(32768*dx*dy)))
                    while candidates()>32768 do s=s*1.01 end
                    points=sample()
                end
            end
            local tw,th=math.min(8192,w+math.ceil(s)),math.min(8192,h+math.ceil(s))
            local sz=s*safe_clamp(P.p3_mag,0,500,100)*.01
            local angle=safe_clamp(P.p3_turn,-720,720,0)+(hex and 30 or 0)
            local initialized=false
            local function draw(points)
                if not initialized then
                    obj.setoption("drawtarget","tempbuffer",tw,th)
                    obj.clearbuffer("tempbuffer",tw,th)
                    initialized=true
                end
                if sz==0 or drawscale==0 then return end
                local color
                for _,p in ipairs(points) do
                    if p[3]~=color then
                        color=p[3]
                        obj.load("figure",P.p3_figure,color,sz,safe_clamp(P.p3_outline,0,4000,4000))
                    end
                    obj.draw(p[1],p[2],0,drawscale,1,0,0,angle)
                end
            end
            if exact and sz>0 and drawscale>0 then
                -- Read the original, never the previous chunk's last figure.
                -- Only large masks need the extra source copy.
                local cache="cache:aul2_tile_source_"..tostring(obj.effect_id or obj.layer or 0)
                points=sample(function(batch)
                    if not initialized and obj.copybuffer(cache,"object")==false then return false end
                    draw(batch)
                    return obj.copybuffer("object",cache)~=false
                end)
                if not points then
                    if initialized then obj.setoption("drawtarget","framebuffer") end
                    return
                end
            end
            draw(points or {})
            obj.copybuffer("object","tempbuffer")
            obj.setoption("drawtarget","framebuffer")
        end)()
        return
    end
    -- Full shared 3D multi-light bus read (_G._AUL2_BUS.lights3d.slots[1..8] + legacy [1] fallback)
    local lights=(function()
    local cur_f_p3 = math_floor(safe_clamp(obj.frame, 0, 1e7, 0))
    local own_x_p3 = safe_clamp(tonumber(obj.x) or 0.0, -1e6, 1e6, 0.0) + safe_clamp(tonumber(obj.ox) or 0.0, -1e6, 1e6, 0.0)
    local own_y_p3 = safe_clamp(tonumber(obj.y) or 0.0, -1e6, 1e6, 0.0) + safe_clamp(tonumber(obj.oy) or 0.0, -1e6, 1e6, 0.0)
    local own_z_p3 = safe_clamp(tonumber(obj.z) or 0.0, -1e6, 1e6, 0.0) + safe_clamp(tonumber(obj.oz) or 0.0, -1e6, 1e6, 0.0)
    local lights = {}
    local function push_p3_light(lt)
        local lk = tonumber(lt.kind) or 0
        local dx, dy, dz
        if lk == 1 then
            dx = -(safe_clamp(tonumber(lt.dx), -10.0, 10.0, 0.45))
            dy = -(safe_clamp(tonumber(lt.dy), -10.0, 10.0, 0.58))
            dz = -(safe_clamp(tonumber(lt.dz), -10.0, 10.0, 0.68))
        else
            dx = safe_clamp(tonumber(lt.x), -1e5, 1e5, -450.0) - own_x_p3
            dy = safe_clamp(tonumber(lt.y), -1e5, 1e5, -580.0) - own_y_p3
            dz = safe_clamp(tonumber(lt.z), -1e5, 1e5, -680.0) - own_z_p3
        end
        local dl = math_sqrt(dx * dx + dy * dy + dz * dz) + 1e-5
        local lx, ly, lz = dx / dl, dy / dl, dz / dl
        local hx, hy, hz = lx, ly, lz - 1.0
        local hl = math_sqrt(hx * hx + hy * hy + hz * hz) + 1e-6
        lights[#lights + 1] = {
            lx = lx, ly = ly, lz = lz,
            hx = hx / hl, hy = hy / hl, hz = hz / hl,
            r = safe_clamp(tonumber(lt.r), 0.0, 4.0, 1.0),
            g = safe_clamp(tonumber(lt.g), 0.0, 4.0, 1.0),
            b = safe_clamp(tonumber(lt.b), 0.0, 4.0, 1.0),
            inten = safe_clamp(tonumber(lt.intensity), 0.0, 8.0, 1.0)
        }
    end

    local lbus = _G._AUL2_BUS and _G._AUL2_BUS.lights3d
    if raw_type(lbus) == "table" then
        if raw_type(lbus.slots) == "table" then
            for s = 1, 8 do
                local lt = lbus.slots[s]
                if raw_type(lt) == "table" and (lt.frame == nil or lt.frame == cur_f_p3) then
                    push_p3_light(lt)
                end
            end
        elseif raw_type(lbus[1]) == "table" then
            push_p3_light(lbus[1])
        end
    end
    if #lights == 0 then
        push_p3_light({ kind = 1, dx = 0.45, dy = 0.58, dz = 0.68, r = 1.0, g = 1.0, b = 1.0, intensity = 1.0 })
    end

    return lights
    end)()

    local overlays
    if ((preset==0 and P.p3_mode==4) or preset==4) and B and B.getcolor then
        overlays=B.getcolor.collect(obj,"pixel")
        if preset==0 then
            if P.gc_dlines and P.gc_dlines~=0 then
                overlays.line=overlays.line or {width=P.gc_dot_width,dist=P.gc_dot_dist,progress=gc_dot_progress}
            end
            if P.p3_surface~=0 and P.p3_fill and P.p3_fill>0 then
                overlays.poly=overlays.poly or {opacity=P.p3_fill,tri=1}
            end
        end
        local draw_lines=preset==4 and P.gc_lines
        if not overlays.line and draw_lines and draw_lines~=0 then
            overlays.line={width=P.gc_l_width,dist=P.gc_l_dist,opacity=P.gc_l_opacity,progress=gc_l_progress,
                mode=P.gc_l_mode,fade=P.gc_l_fade,gradient=P.gc_l_gradient,limit=P.gc_l_limit,
                shuffle=P.gc_l_shuffle,radius=P.gc_l_radius,network=P.gc_l_network,fit=P.gc_fit}
        end
        if preset==4 and not overlays.poly and P.gc_faces and P.gc_faces~=0 then
            overlays.poly={topology=P.gc_p_topology,radius=P.gc_p_radius,limit=P.gc_p_limit,
                opacity=P.gc_p_opacity,diffuse=P.gc_p_diffuse,ambient=P.gc_p_ambient,specular=P.gc_p_specular,
                reflect=P.gc_p_reflect,shine=P.gc_p_shine,env=P.gc_p_env,source=P.gc_p_source,
                amount=P.gc_p_amount,rough=P.gc_p_rough,angle=P.gc_p_angle,tri=P.gc_p_tri,
                texture=P.gc_p_texture,dist=P.gc_p_dist,fade=P.gc_p_fade,random=P.gc_p_random,
                seed=P.gc_p_seed,fit=P.gc_p_fit}
        end
        if overlays.poly then overlays.poly.lights=lights end
        if preset==4 then
            overlays.main=overlays.main or {size=P.gc_m_size,sx=P.gc_m_sx,sy=P.gc_m_sy,form=P.gc_m_form,
                cols=P.gc_m_cols,rows=P.gc_m_rows,figure=P.gc_m_figure,binary=P.gc_m_binary,
                pad=P.gc_m_pad,points=P.gc_points,point_opacity=P.gc_m_opacity}
            if P.gc_source==1 or P.gc_source==3 then
                local fly={count=P.gc_free_count,time=motion_time,speed=P.gc_free_speed,depth=P.gc_free_depth,flight=P.gc_flight,
                    seed=P.gc_free_seed,radius=P.gc_free_radius,limit=P.gc_free_limit,bus=P.gc_free_bus,
                    slot=P.gc_free_slot,first=P.gc_free_a,last=P.gc_free_b}
                if P.gc_source==3 then
                    overlays.main.form=0
                    overlays.flight=fly
                else
                    overlays.free=fly
                end
            elseif P.gc_source==2 then
                overlays.mesh={from=P.gc_mesh_a,to=P.gc_mesh_b,progress=gc_mesh_mix,height=P.gc_mesh_height,
                    twist=P.gc_mesh_twist,rx=P.gc_mesh_rx,ry=P.gc_mesh_ry,rz=P.gc_mesh_rz}
            end
            if P.gc_field and P.gc_field~=0 then
                if raw_type(obj.setanchor)=="function" then
                    pcall(obj.setanchor,"gc_fx,gc_fy",0,"small","color",0x38bdf8)
                    if sync then sync() end
                end
                overlays.field={mode=P.gc_field,time=motion_time,speed=P.gc_f_speed,strength=P.gc_f_strength,
                    radius=P.gc_f_radius,x=P.gc_fx,y=P.gc_fy,depth=P.gc_f_depth,spring=P.gc_f_spring,
                    damping=P.gc_f_damping,reverse=P.gc_f_reverse,seed=P.gc_f_seed}
            end
            B.getcolor.draw(obj,overlays)
            return
        end
    end
    render_volume(w,h,preset,lights,overlays,{
            mode=P.p3_mode,dot_fig=P.p3_dot_fig,vox_lw=P.p3_vox_lw,vox_fill=P.p3_vox_fill,
            shape=P.p3_shape,morph=p3_morph,step=P.p3_step,dmap_slot=P.p3_dmap_slot,file=(P.p3_file_use==1 and P.p3_file_layer or P.p3_file),
            ch=P.p3_ch,disp=P.p3_disp,scdrv=P.p3_scdrv,twx=P.p3_twx,twy=P.p3_twy,twz=P.p3_twz,
            noise=P.p3_noise,delay=P.p3_delay
        })
end

function M.run_get_color(obj, P, ps_name, sync)
    local _abgpu = package and package.loaded and package.loaded.aul2box
    if not _abgpu then local ok,m=pcall(require,"aul2box"); if ok then _abgpu=m end end
    local obj = _abgpu and _abgpu.bind and _abgpu.bind(obj) or obj
    local _abpx = _abgpu and _abgpu.render and _abgpu.render.pixel or function(o,...) return o.pixelshader(...) end
    local _ablast = _abgpu and _abgpu.render and _abgpu.render.final_pixel or _abpx
    local raw_type   = _G.type
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local tbl_sort   = table.sort

    local B = package and package.loaded and package.loaded.aul2box
    if type(B) ~= "table" then
        local ok, mod = pcall(require, "aul2box")
        if not ok and package and package.path then
            local old = package.path
            local paths = old .. ";" .. old:gsub("[^;\\/]+[/\\]%?%.lua", "?.lua")
            local dir = obj and type(obj.getinfo)=="function" and obj.getinfo("script_path") or ""
            if dir~="" then paths=paths..";"..dir.."\\?.lua;"..dir.."\\..\\?.lua" end
            package.path = paths
            ok, mod = pcall(require, "aul2box")
            package.path = old
        end
        B = ok and type(mod)=="table" and mod or nil
    end
    local ok_ffi, ffi = pcall(require, "ffi")
    if not ok_ffi or raw_type(ffi) ~= "table" then ffi = nil end

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end

    local function sat01(x)
        if not (x >= 0.0) then return 0.0 end
        if not (x <= 1.0) then return 1.0 end
        return x
    end

    local function rgb_to_hex(r, g, b)
        return math_floor(sat01(r) * 255.0 + 0.5) * 65536
             + math_floor(sat01(g) * 255.0 + 0.5) * 256
             + math_floor(sat01(b) * 255.0 + 0.5)
    end

    local function get_rgba_ptr(buf_name)
        if raw_type(obj.getpixeldata) ~= "function" then return nil, nil, 0, 0 end
        local ok, data, pw, ph = pcall(obj.getpixeldata, buf_name, "rgba")
        if not ok or not data or raw_type(pw) ~= "number" or raw_type(ph) ~= "number" or pw <= 0 or ph <= 0 then
            return nil, nil, 0, 0
        end
        local ptr = nil
        if ffi then
            local ok_c, p = pcall(ffi.cast, "const uint8_t*", data)
            if ok_c and p ~= nil then
                ptr = p
                _G._AUL2_PIX_PIN = data
            end
        end
        return data, ptr, pw, ph
    end

    local function sample_pixel_rgba(ptr, pw, ph, px, py)
        local ix = math_max(0, math_min(pw - 1, math_floor(px)))
        local iy = math_max(0, math_min(ph - 1, math_floor(py)))
        if ptr ~= nil then
            local o = (iy * pw + ix) * 4
            return ptr[o] / 255.0, ptr[o + 1] / 255.0, ptr[o + 2] / 255.0, ptr[o + 3] / 255.0
        end
        if raw_type(obj.getpixel) == "function" then
            local ok, r, g, b, a = pcall(obj.getpixel, ix, iy, "rgb")
            if ok and raw_type(r) == "number" and raw_type(g) == "number" and raw_type(b) == "number" then
                local af = raw_type(a) == "number" and (a > 1.0 and (a / 255.0) or a) or 1.0
                return sat01(r / 255.0), sat01(g / 255.0), sat01(b / 255.0), sat01(af)
            end
        end
        local col, a = obj.getpixel(ix, iy, "col")
        if raw_type(col) ~= "number" then return 0, 0, 0, 0 end
        return math_floor(col / 65536) / 255, math_floor(col / 256) % 256 / 255, col % 256 / 255, a or 1
    end

    local function push_quad_col(verts, vn, x0, y0, x1, y1, x2, y2, x3, y3, z, r, g, b, a)
        local pr, pg, pb = r * a, g * a, b * a
        verts[vn + 1] = { x0, y0, z, pr, pg, pb, a }
        verts[vn + 2] = { x1, y1, z, pr, pg, pb, a }
        verts[vn + 3] = { x2, y2, z, pr, pg, pb, a }
        verts[vn + 4] = { x3, y3, z, pr, pg, pb, a }
        return vn + 4
    end

    local function sort_desc_weight(a, b) return a.weight > b.weight end

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and h >= 1) then return end
    w = math_floor(safe_clamp(w, 1, 8192, 1))
    h = math_floor(safe_clamp(h, 1, 8192, 1))

    local frame  = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local has_ps = (raw_type(obj.pixelshader) == "function")
    local nat    = B and B.core() or nil

    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.colors = _G._AUL2_BUS.colors or {}

    local role    = math_floor(safe_clamp(P.gc_role, 0, 2, 1))
    local ch      = math_floor(safe_clamp(P.gc_ch, 1, 16, 1))
    local pos_src = math_floor(safe_clamp(P.gc_pos_src, 0, 1, 0))
    local b_slot  = math_floor(safe_clamp(P.gc_bus_slot, 1, 16, 1))
    local n_pts   = math_floor(safe_clamp(P.gc_pts_n, 1, 16, 4))
    local pal_k   = math_floor(safe_clamp(P.gc_pal_k, 2, 8, 5))
    local rec_m   = math_floor(safe_clamp(P.gc_recolor, 0, 3, 2))
    local rec_mix = safe_clamp(P.gc_mix, 0.0, 100.0, 85.0) * 0.01
    local lum_pow = safe_clamp(P.gc_lpow, 0.25, 4.0, 1.0)
    local sw_h    = math_floor(safe_clamp(P.gc_swh, 16, 160, 44))
    local hw, hh  = w * 0.5, h * 0.5

    if P.gc_reflect==1 then
        -- Keep reflection data separate from the Oklab palette, scoped to this scene and frame.
        local mesh
        if role==2 then
            mesh=B.bus.read_render("reflect_mesh",obj,ch,0)
            if not mesh then return end
        else
            local nx,ny=math_floor(safe_clamp(P.gc_divx,3,96,12)),math_floor(safe_clamp(P.gc_divy,1,96,12))
            local scale=safe_clamp(P.gc_width,0,2500,300)
            local jitter=safe_clamp(P.gc_rand,-200,200,10)*.01
            local function axis(vec,k)
                return safe_clamp(type(vec)=="table" and vec[k] or vec,-10000,10000,100)*.01
            end
            local tm=obj.time or 0
            local function drift(interval,seed,k)
                -- Reflection-Getpixel scales the three control vectors before
                -- interpolation. Keep host inputs in the same units and order.
                local t=tm*100/interval
                local left=math_floor(t)
                local f=t-left
                local a=obj.rand(-100000,100000,seed,left+k)*.001
                local b=obj.rand(-100000,100000,seed,left+1+k)*.001
                local c=obj.rand(-100000,100000,seed,left+2+k)*.001
                if type(obj.interpolation)=="function" then
                    local ok,v=pcall(obj.interpolation,f,a,a,a,a,b,b,b,b,c,c,c,c)
                    if ok and type(v)=="number" and v>=-1e10 and v<=1e10 then return v end
                end
                local f2=f*f
                return .5*(2*a+(b-a)*f+(-3*a+4*b-c)*f2+(2*a-3*b+c)*f2*f)
            end
            local fx,fy=axis(P.gc_freq,1),axis(P.gc_freq,2)
            local tx,ty=tm*axis(P.gc_rate,1),tm*axis(P.gc_rate,2)
            local lights={}
            if P.gc_scene==1 then
                local slots=_G._AUL2_BUS.lights3d
                slots=slots and slots.slots
                for i=1,8 do
                    local l=slots and slots[i]
                    if l and (not l.frame or l.frame==frame) then lights[#lights+1]=l end
                end
            end
            if type(P.gc_layers)=="table" then
                for i=1,math_min(#P.gc_layers,16) do
                    local layer=math_floor(safe_clamp(P.gc_layers[i],0,10000,0))
                    if layer>0 then
                        local function get(k)
                            local ok,v=pcall(obj.getvalue,"layer"..layer.."."..k)
                            if ok and type(v)=="number" then return v end
                        end
                        local x=get("x")
                        if x then
                            lights[#lights+1]={x=x,y=get("y") or 0,z=get("z") or 0,intensity=(get("zoom") or 100)*.01}
                        end
                    end
                end
            end
            local color=P.gc_light or 0xf9c145
            mesh={nx=nx,ny=ny,sphere=P.gc_sphere==1,lights=lights,
                r=math_floor(color/65536)/255,g=math_floor(color/256)%256/255,b=color%256/255,
                power=P.gc_power*.01,boost=1+P.gc_boost*.01,shadow=P.gc_shadow*.01}
            local data,ptr,pw,ph=get_rgba_ptr("object")
            if not ptr then pw,ph=w,h end
            local yc=type(obj.getpixel)=="function"
            for i=0,nx-1 do
                local u=i/(nx-1)
                local sx=math.sin(tx+u*3.1415*fx)*P.gc_wave
                local angle=-2*math.pi*i/nx
                for j=0,ny do
                    local v=j/ny
                    local ix,iy=math_floor((pw-1)/nx*i),math_floor((ph-1)/(ny+1)*j)
                    local r,g,b,a=sample_pixel_rgba(ptr,pw,ph,ix,iy)
                    local R8,G8,B8=math_floor(r*255+.5),math_floor(g*255+.5),math_floor(b*255+.5)
                    local lum=(math_floor((4918*R8+354)/1024)+math_floor((9655*G8+585)/1024)+math_floor((1875*B8+523)/1024))/4096
                    -- Reflection uses both Y and alpha at the legacy 4096 scale.
                    if yc then
                        local ok,Y,cb,cr,alpha=pcall(obj.getpixel,ix,iy,"yc")
                        if ok and type(Y)=="number" and type(alpha)=="number" and alpha%1==0 then
                            lum,a=Y/4096,alpha/4096
                        else yc=false end
                    end
                    local sy=math.sin(ty+v*3.1415*fy)*P.gc_wave
                    local z=sx+sy+lum*a*P.gc_z*10
                    if jitter~=0 then
                        local k=i*nx+j
                        local r1,r2=obj.rand(-100,100,1,k-1000)*.01,obj.rand(-100,100,2,k+2000)*.01
                        z=z+(sx*r1+sy*r2)*math.abs(jitter)+jitter*(drift(100,i,k)+drift(300,j,k)-sx-sy)
                    end
                    local x,y=(u-.5)*w*scale*.01,(v-.5)*h*scale*.01
                    if mesh.sphere then
                        local radius,theta=scale+z+lum*lum,v*math.pi
                        local d=math.sin(theta)*radius
                        x,y,z=d*math.sin(angle),-math.cos(theta)*radius,d*math.cos(angle)
                    end
                    mesh[#mesh+1]={x,y,z,r,g,b,a}
                end
            end
            _G._AUL2_PIX_PIN,data,ptr=nil,nil,nil
            local bus=_G._AUL2_BUS
            bus.reflect_mesh=bus.reflect_mesh or {}
            bus.reflect_mesh[B.bus.render_key(obj,ch)]=B.bus.stamp_render(mesh,obj)
            if role==0 then return end
        end
        local cam=obj.getoption("camera_param") or {}
        local function length(x,y,z) return math.sqrt(x*x+y*y+z*z) end
        local vx,vy,vz=(cam.tx or 0)-(cam.x or 0),(cam.ty or 0)-(cam.y or 0),(cam.tz or 0)-(cam.z or -1000)
        local len=length(vx,vy,vz)
        if len<1e-8 then vx,vy,vz=0,0,1 else vx,vy,vz=vx/len,vy/len,vz/len end
        local ox,oy,oz=(obj.x or 0)+(obj.ox or 0),(obj.y or 0)+(obj.oy or 0),(obj.z or 0)+(obj.oz or 0)
        local rx,ry,rz=math.rad(obj.rx or 0),math.rad(obj.ry or 0),math.rad(obj.rz or 0)
        local sx,cx,sy,cy,sz,cz=math.sin(rx),math.cos(rx),math.sin(ry),math.cos(ry),math.sin(rz),math.cos(rz)
        -- Shade in scene space but draw local geometry so the host applies its transform once.
        local function world(x,y,z)
            x,y=x*cz-y*sz,x*sz+y*cz
            x,z=x*cy+z*sy,z*cy-x*sy
            return x,y*cx-z*sx,y*sx+z*cx
        end
        local verts={}
        local function flush()
            if #verts>0 then obj.drawpoly(verts,3); verts={} end
        end
        local function blend(base,lit,amount)
            if P.gc_blend==1 then lit=base+lit
            elseif P.gc_blend==2 then lit=1-(1-base)*(1-lit)
            elseif P.gc_blend==3 then lit=math_max(base,lit) end
            return sat01(base+(lit-base)*amount)
        end
        local function face(i,j,k,sample)
            local a,mid,c=mesh[i],mesh[j],mesh[k]
            local alpha=P.gc_use_alpha==1 and sample[7] or 1
            if P.gc_cut==1 then alpha=alpha>P.gc_min*.01 and 1 or 0 end
            if alpha<=0 then return end
            local x,y,z=mid[1]-a[1],mid[2]-a[2],mid[3]-a[3]
            local u,v,w0=c[1]-a[1],c[2]-a[2],c[3]-a[3]
            local extent=math_max(length(x,y,z),length(u,v,w0),length(x-u,y-v,z-w0))
            alpha=alpha*sat01((2700-extent)/500)
            if alpha<=0 then return end
            local nx,ny,nz=world(y*w0-z*v,z*u-x*w0,x*v-y*u)
            local d=length(nx,ny,nz)
            if d<1e-10 then return end
            nx,ny,nz=nx/d,ny/d,nz/d
            local px,py,pz=world(a[1]+(x+u)/3,a[2]+(y+v)/3,a[3]+(z+w0)/3)
            local zoom=obj.zoom or 1
            px,py,pz=ox+zoom*px,oy+zoom*py,oz+zoom*pz
            local function tint(t,lr,lg,lb)
                local level=mesh.boost/(1+16*(1-t)^(2*mesh.power))
                local shade=1-sat01(level*4.5)
                local factor=1-shade*mesh.shadow
                return sat01((sample[4]+lr*level-32/255*shade)*factor),
                       sat01((sample[5]+lg*level-18/255*shade)*factor),
                       sat01((sample[6]+lb*level-64/255*shade)*factor)
            end
            local r,g,b=sample[4],sample[5],sample[6]
            local best=0
            for _,lt in ipairs(mesh.lights) do
                local directional=lt.kind==1
                local lx,ly,lz=(lt.x or 0)-px,(lt.y or 0)-py,(lt.z or 0)-pz
                if directional then lx,ly,lz=-(lt.dx or 0),-(lt.dy or 0),-(lt.dz or 1) end
                local dist=math_max(length(lx,ly,lz),1e-9)
                local att=directional and 1 or (1-sat01((dist-(lt.radius or 300))/math_max(lt.falloff or 3000,1)))^2
                local q=2*(nx*lx+ny*ly+nz*lz)
                local t=sat01(((lx-q*nx)*vx+(ly-q*ny)*vy+(lz-q*nz)*vz)/dist*att*(lt.intensity or 1))
                if P.gc_multi==1 and t>0 then
                    local rr,gg,bb=tint(t,lt.r or mesh.r,lt.g or mesh.g,lt.b or mesh.b)
                    r,g,b=blend(r,rr,t),blend(g,gg,t),blend(b,bb,t)
                end
                best=math_max(best,t)
            end
            if P.gc_multi~=1 then r,g,b=tint(best,mesh.r,mesh.g,mesh.b) end
            local function add(p) verts[#verts+1]={p[1],p[2],p[3],r*alpha,g*alpha,b*alpha,alpha} end
            add(a);add(mid);add(c)
            if #verts>=12288 then flush() end
        end
        local stride=mesh.ny+1
        for x=0,mesh.nx-(mesh.sphere and 1 or 2) do
            for y=1,mesh.ny do
                local i,j=x*stride+y,((x+1)%mesh.nx)*stride+y
                if x%2==0 then
                    face(i,j,j+1,mesh[i]);face(i,j+1,i+1,mesh[i])
                else
                    face(i,j,i+1,mesh[i]);face(j,j+1,i+1,mesh[i])
                end
            end
        end
        flush()
        return
    end

    if role == 2 then
        local bus = _G._AUL2_BUS.colors[ch]
        if raw_type(bus) ~= "table" or (bus.matches and not bus:matches(obj)) then return end
        local pal = bus.palette
        if raw_type(pal) ~= "table" or #pal == 0 then pal = bus.colors end
        if raw_type(pal) ~= "table" or #pal == 0 then return end
        local avg = bus.avg or pal[1]
        local k_use = math_min(8, #pal)
        local cbuf = {}
        for i = 1, 8 do
            local entry = pal[math_min(i, k_use)]
            local base = (i - 1) * 3
            cbuf[base + 1] = safe_clamp(entry and entry.r, 0.0, 1.0, 0.5)
            cbuf[base + 2] = safe_clamp(entry and entry.g, 0.0, 1.0, 0.5)
            cbuf[base + 3] = safe_clamp(entry and entry.b, 0.0, 1.0, 0.5)
        end
        cbuf[25] = safe_clamp(avg.r, 0.0, 1.0, 0.5)
        cbuf[26] = safe_clamp(avg.g, 0.0, 1.0, 0.5)
        cbuf[27] = safe_clamp(avg.b, 0.0, 1.0, 0.5)
        cbuf[28] = rec_m
        cbuf[29] = rec_mix
        cbuf[30] = lum_pow
        cbuf[31] = k_use
        cbuf[32] = 0.0
        if has_ps then
            _ablast(obj, ps_name or "ps_pc_recolor_bus@CinematicPost@Aul2Box_Shader", "object", "object", cbuf, "copy", "clamp")
        end
        return
    end

    if pos_src == 0 and raw_type(obj.setanchor) == "function" then
        pcall(obj.setanchor, "gc_pts", n_pts, "small", "color", 0x38bdf8)
        if sync then sync() end
    end

    local bus_coords = nil
    if pos_src == 1 then
        bus_coords = {}
        local bc_n = 0
        local own_x = safe_clamp(tonumber(obj.x) or 0.0, -1e6, 1e6, 0.0) + safe_clamp(tonumber(obj.ox) or 0.0, -1e6, 1e6, 0.0)
        local own_y = safe_clamp(tonumber(obj.y) or 0.0, -1e6, 1e6, 0.0) + safe_clamp(tonumber(obj.oy) or 0.0, -1e6, 1e6, 0.0)
        local n3 = _G._AUL2_BUS.nodes3d
        if raw_type(n3) == "table" and raw_type(n3[b_slot]) == "table" and raw_type(n3[b_slot].pts) == "table" then
            local pts = n3[b_slot].pts
            for k = 1, math_min(n_pts, #pts) do
                local p = pts[k]
                if raw_type(p) == "table" and raw_type(p[1]) == "number" and raw_type(p[2]) == "number" then
                    bc_n = bc_n + 1
                    bus_coords[bc_n] = { safe_clamp(p[1] - own_x, -hw, hw, 0.0), safe_clamp(p[2] - own_y, -hh, hh, 0.0) }
                end
            end
        end
        if bc_n == 0 then
            local pools = { _G._AUL2_BUS.targets, _G._AUL2_BUS.cam_targets, _G._AUL2_BUS.kinematics, _G._AUL2_BUS.field }
            for pi = 1, 4 do
                local pool = pools[pi]
                if raw_type(pool) == "table" then
                    for s = 1, 16 do
                        local e = pool[s]
                        if raw_type(e) == "table" then
                            local ex, ey = e.x, e.y
                            if ex == nil and raw_type(e.cur) == "table" then ex, ey = e.cur.x, e.cur.y end
                            if raw_type(ex) == "number" and raw_type(ey) == "number" then
                                bc_n = bc_n + 1
                                bus_coords[bc_n] = { safe_clamp(ex - own_x, -hw, hw, 0.0), safe_clamp(ey - own_y, -hh, hh, 0.0) }
                                if bc_n >= n_pts then break end
                            end
                        end
                    end
                end
                if bc_n >= n_pts then break end
            end
        end
    end

    local data, ptr, pw, ph = get_rgba_ptr("object")
    if pw <= 0 or ph <= 0 then pw, ph = w, h end

    local colors = {}
    local hex_list = {}
    for i = 1, n_pts do
        local ax, ay
        if bus_coords and bus_coords[i] then
            ax, ay = bus_coords[i][1], bus_coords[i][2]
        else
            ax = (raw_type(P.gc_pts) == "table" and safe_clamp(tonumber(P.gc_pts[(i - 1) * 2 + 1]), -hw, hw, 0.0)) or 0.0
            ay = (raw_type(P.gc_pts) == "table" and safe_clamp(tonumber(P.gc_pts[(i - 1) * 2 + 2]), -hh, hh, 0.0)) or 0.0
        end
        local r, g, b, a = sample_pixel_rgba(ptr, pw, ph, (ax + hw) * (pw / math_max(w, 1)), (ay + hh) * (ph / math_max(h, 1)))
        local hx = rgb_to_hex(r, g, b)
        colors[i] = { r = r, g = g, b = b, a = a, hex = hx, x = ax, y = ay }
        hex_list[i] = hx
    end

    local ar, ag, ab, acnt = 0.0, 0.0, 0.0, 0.0
    for gy = 0, 15 do
        local py = (gy + 0.5) * (ph / 16.0)
        for gx = 0, 15 do
            local r, g, b, a = sample_pixel_rgba(ptr, pw, ph, (gx + 0.5) * (pw / 16.0), py)
            if a > 0.04 then ar = ar + r * a; ag = ag + g * a; ab = ab + b * a; acnt = acnt + a end
        end
    end
    if acnt > 1e-4 then ar, ag, ab = ar / acnt, ag / acnt, ab / acnt
    else ar, ag, ab = colors[1].r, colors[1].g, colors[1].b end
    local avg_hex = rgb_to_hex(ar, ag, ab)
    local avg_lum = sat01(0.2126 * ar + 0.7152 * ag + 0.0722 * ab)

    local palette = {}
    local used_native_km = false
    if data and nat and raw_type(nat.kmeans_oklab) == "function" then
        local ok_km, pal_rgb, counts = pcall(nat.kmeans_oklab, data, pw, ph, pal_k, 16, false)
        if ok_km and raw_type(pal_rgb) == "table" and #pal_rgb >= 3 then
            local k_got = math_min(pal_k, math_floor(#pal_rgb / 3))
            local total_c = 0
            for k = 1, k_got do total_c = total_c + ((raw_type(counts) == "table" and tonumber(counts[k])) or 1) end
            total_c = math_max(total_c, 1)
            for k = 1, k_got do
                local pr = sat01((tonumber(pal_rgb[(k - 1) * 3 + 1]) or 0) / 255.0)
                local pg = sat01((tonumber(pal_rgb[(k - 1) * 3 + 2]) or 0) / 255.0)
                local pb = sat01((tonumber(pal_rgb[(k - 1) * 3 + 3]) or 0) / 255.0)
                local wt = ((raw_type(counts) == "table" and tonumber(counts[k])) or 1) / total_c
                palette[k] = { r = pr, g = pg, b = pb, hex = rgb_to_hex(pr, pg, pb), weight = wt }
            end
            tbl_sort(palette, sort_desc_weight)
            used_native_km = true
        end
    end

    if not used_native_km then
        local pool, pn = {}, 0
        for gy = 0, 11 do
            local py = (gy + 0.5) * (ph / 12.0)
            for gx = 0, 11 do
                local r, g, b, a = sample_pixel_rgba(ptr, pw, ph, (gx + 0.5) * (pw / 12.0), py)
                if a > 0.05 then pn = pn + 1; pool[pn] = { r = r, g = g, b = b } end
            end
        end
        if pn == 0 then
            for k = 1, pal_k do
                local c = colors[math_min(k, #colors)]
                palette[k] = { r = c.r, g = c.g, b = c.b, hex = c.hex, weight = 1.0 / pal_k }
            end
        else
            palette[1] = { r = pool[1].r, g = pool[1].g, b = pool[1].b, hex = rgb_to_hex(pool[1].r, pool[1].g, pool[1].b), weight = 1.0 / pal_k }
            for k = 2, pal_k do
                local best_i, best_d = 1, -1.0
                for i = 1, pn do
                    local md = 1e9
                    for j = 1, k - 1 do
                        local dr, dg, db = pool[i].r - palette[j].r, pool[i].g - palette[j].g, pool[i].b - palette[j].b
                        local d2 = dr * dr + dg * dg + db * db
                        if d2 < md then md = d2 end
                    end
                    if md > best_d then best_d = md; best_i = i end
                end
                local c = pool[best_i]
                palette[k] = { r = c.r, g = c.g, b = c.b, hex = rgb_to_hex(c.r, c.g, c.b), weight = 1.0 / pal_k }
            end
        end
    end
    data, ptr, _G._AUL2_PIX_PIN = nil, nil, nil

    local pal_hex = {}
    for i = 1, #palette do pal_hex[i] = palette[i].hex end

    local entry = {
        colors = colors, avg = { r = ar, g = ag, b = ab, hex = avg_hex },
        palette = palette, lum = avg_lum, hex = pal_hex, anchor_hex = hex_list,
        frame = frame, layer = obj.layer or 0
    }

    if B and B.bus then B.bus.stamp_render(entry,obj) end
    _G._AUL2_BUS.colors[ch] = entry

    if role == 1 then
        obj.setoption("drawtarget", "tempbuffer", w, h)
        obj.clearbuffer("tempbuffer", w, h)
        obj.draw(0, 0, 0, 1.0, 1.0)
        local verts, vn = {}, 0
        local bar_y1 = hh - 8.0
        local bar_y0 = bar_y1 - sw_h
        local pad_x = 12.0
        local total_w = math_max(32.0, w - pad_x * 2.0)
        local sw_w = total_w / (#palette + 1)
        vn = push_quad_col(verts, vn,
            -hw + pad_x - 3.0, bar_y0 - 3.0, hw - pad_x + 3.0, bar_y0 - 3.0,
             hw - pad_x + 3.0, bar_y1 + 3.0, -hw + pad_x - 3.0, bar_y1 + 3.0,
            0.0, 0.06, 0.08, 0.12, 0.85)
        local sx0 = -hw + pad_x
        vn = push_quad_col(verts, vn,
            sx0 + 2.0, bar_y0 + 2.0, sx0 + sw_w - 2.0, bar_y0 + 2.0,
            sx0 + sw_w - 2.0, bar_y1 - 2.0, sx0 + 2.0, bar_y1 - 2.0,
            0.0, ar, ag, ab, 1.0)
        for k = 1, #palette do
            local p = palette[k]
            local x0 = -hw + pad_x + k * sw_w
            vn = push_quad_col(verts, vn,
                x0 + 2.0, bar_y0 + 2.0, x0 + sw_w - 2.0, bar_y0 + 2.0,
                x0 + sw_w - 2.0, bar_y1 - 2.0, x0 + 2.0, bar_y1 - 2.0,
                0.0, p.r, p.g, p.b, 1.0)
        end
        for i = 1, n_pts do
            local c = colors[i]
            vn = push_quad_col(verts, vn, c.x - 10, c.y - 10, c.x + 10, c.y - 10, c.x + 10, c.y + 10, c.x - 10, c.y + 10, 0.0, 0.96, 0.98, 1.0, 0.92)
            vn = push_quad_col(verts, vn, c.x - 6, c.y - 6, c.x + 6, c.y - 6, c.x + 6, c.y + 6, c.x - 6, c.y + 6, 0.0, c.r, c.g, c.b, 1.0)
        end
        if vn >= 4 then obj.drawpoly(verts, 4) end
        obj.copybuffer("object", "tempbuffer")
        obj.setoption("drawtarget", "framebuffer")
    end
end

function M.run_mosaic_art(obj, P, ps_name)
    local _abgpu = package and package.loaded and package.loaded.aul2box
    if not _abgpu then local ok,m=pcall(require,"aul2box"); if ok then _abgpu=m end end
    local obj = _abgpu and _abgpu.bind and _abgpu.bind(obj) or obj
    local _abpx = _abgpu and _abgpu.render and _abgpu.render.pixel or function(o,...) return o.pixelshader(...) end
    local _ablast = _abgpu and _abgpu.render and _abgpu.render.final_pixel or _abpx
    local raw_type   = _G.type
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local str_lower  = string.lower

    local B = package and package.loaded and package.loaded.aul2box
    if type(B) ~= "table" then
        local ok, mod = pcall(require, "aul2box")
        if not ok and package and package.path then
            local old = package.path
            local paths = old .. ";" .. old:gsub("[^;\\/]+[/\\]%?%.lua", "?.lua")
            local dir = obj and type(obj.getinfo)=="function" and obj.getinfo("script_path") or ""
            if dir~="" then paths=paths..";"..dir.."\\?.lua;"..dir.."\\..\\?.lua" end
            package.path = paths
            ok, mod = pcall(require, "aul2box")
            package.path = old
        end
        B = ok and type(mod)=="table" and mod or nil
    end
    local ok_ffi, ffi = pcall(require, "ffi")
    if not ok_ffi or raw_type(ffi) ~= "table" then ffi = nil end

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end

    local function sat01(x)
        if not (x >= 0.0) then return 0.0 end
        if not (x <= 1.0) then return 1.0 end
        return x
    end

    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0,
               (math_floor(c / 256) % 256) / 255.0,
               (c % 256) / 255.0
    end

    local function rgb_to_oklab_fast(r, g, b)
        if B and raw_type(B.srgb_to_oklab) == "function" then return B.srgb_to_oklab(r, g, b) end
        local l = 0.41222147 * r + 0.53633254 * g + 0.05144599 * b
        local m = 0.21190350 * r + 0.68069955 * g + 0.10739696 * b
        local s = 0.08830246 * r + 0.28171884 * g + 0.62997870 * b
        local l_ = (l > 0.0) and (l ^ (1.0 / 3.0)) or 0.0
        local m_ = (m > 0.0) and (m ^ (1.0 / 3.0)) or 0.0
        local s_ = (s > 0.0) and (s ^ (1.0 / 3.0)) or 0.0
        return 0.21045426 * l_ + 0.79361779 * m_ - 0.00407205 * s_,
               1.97799850 * l_ - 2.42859220 * m_ + 0.45059371 * s_,
               0.02590404 * l_ + 0.78277177 * m_ - 0.80867577 * s_
    end

    local function is_img_file(path)
        if raw_type(path) ~= "string" then return false end
        local ext = str_lower(path:match("%.([A-Za-z0-9]+)$") or "")
        return ext == "png" or ext == "jpg" or ext == "jpeg" or ext == "bmp" or ext == "webp"
    end

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and h >= 1) then return end
    w = math_floor(safe_clamp(w, 1, 8192, 1))
    h = math_floor(safe_clamp(h, 1, 8192, 1))

    local t_mode = math_floor(safe_clamp(P.ma_tile, 0, 7, 5))
    local t_size = safe_clamp(P.ma_size, 4.0, 128.0, 20.0)
    local gap_r  = safe_clamp(P.ma_gap, 0.0, 40.0, 8.0) * 0.01
    local orig_m = safe_clamp(P.ma_orig, 0.0, 100.0, 18.0) * 0.01
    local gr, gg, gb = hex_rgb01(P.ma_grout)

    -- Mode 6: External Folder Photomosaic (写真フォルダ)
    if t_mode == 6 then
        local dir_s = (raw_type(P.ma_dir) == "string") and P.ma_dir:gsub("[/\\]+$", "") or ""
        local t_cap = math_floor(safe_clamp(P.ma_tcap, 4, 256, 24))
        local grid = (P.ma_match==3 or P.ma_match==5) and P.ma_match or 0
        local use_ok = P.ma_oklab~=false and P.ma_oklab~=0
        local function profile(ptr,pw,ph,x0,y0,x1,y1,buf)
            local sr,sg,sb,sa,n=0,0,0,0,0
            for j=0,grid-1 do
                local y=math_min(ph-1,math_floor(y0+(j+.5)*(y1-y0)/grid))
                for i=0,grid-1 do
                    local x=math_min(pw-1,math_floor(x0+(i+.5)*(x1-x0)/grid))
                    local o=(y*pw+x)*4
                    local a=ptr[o+3]/255
                    local r,g,b=ptr[o]/255,ptr[o+1]/255,ptr[o+2]/255
                    if use_ok then r,g,b=rgb_to_oklab_fast(r,g,b) end
                    r,g,b=r*a,g*a,b*a
                    sr,sg,sb,sa=sr+r,sg+g,sb+b,sa+a
                    buf[n+1],buf[n+2],buf[n+3],buf[n+4]=r,g,b,a
                    n=n+4
                end
            end
            local m=grid*grid
            buf.r,buf.g,buf.b,buf.a=sr/m,sg/m,sb/m,sa/m
            return buf
        end
        local function match(tiles,src)
            local best,score=1,math.huge
            local m=grid*grid
            for k=1,#tiles do
                local tile=tiles[k].profile
                local dr,dg,db,da=src.r-tile.r,src.g-tile.g,src.b-tile.b,src.a-tile.a
                -- The distance of means bounds the full sum from below.
                if m*(dr*dr+dg*dg+db*db+da*da)<score then
                    local err=0
                    for i=1,4*m do
                        local delta=src[i]-tile[i]
                        err=err+delta*delta
                        if err>=score then break end
                    end
                    if err<score then best,score=k,err end
                end
            end
            return best
        end
        local tiles = nil

        if dir_s ~= "" then
            _G._AUL2_BUS = _G._AUL2_BUS or {}
            _G._AUL2_BUS.pmosaic_cache = _G._AUL2_BUS.pmosaic_cache or {}
            local cache_key = dir_s .. "|" .. t_cap .. "|" .. grid .. "|" .. tostring(use_ok)
            tiles = _G._AUL2_BUS.pmosaic_cache[cache_key]
            if raw_type(tiles) ~= "table" then
                tiles = {}
                local tn = 0
                local nat = B and B.core() or nil
                if nat and raw_type(nat.dir_list) == "function" then
                    local ok_d, list = pcall(nat.dir_list, dir_s)
                    if ok_d and raw_type(list) == "table" then
                        local thumb_buf = (ffi and raw_type(nat.load_image_wic) == "function") and ffi.new("uint8_t[?]", 16 * 16 * 4) or nil
                        local saved_src = false
                        for idx = 1, #list do
                            local p = list[idx]
                            if is_img_file(p) then
                                local full = p
                                if not full:match("^[A-Za-z]:") and not full:match("^[/\\]") then
                                    full = dir_s .. "\\" .. p
                                end
                                local ar, ag, ab, got_avg, samples = 0.5, 0.5, 0.5, false,nil
                                if thumb_buf ~= nil then
                                    local ok_w, ok_img = pcall(nat.load_image_wic, full, thumb_buf, 16, 16)
                                    if ok_w and ok_img then
                                        if grid>0 then samples=profile(thumb_buf,16,16,0,0,16,16,{}) end
                                        local sr, sg, sb, sw_c = 0.0, 0.0, 0.0, 0.0
                                        for k = 0, 255 do
                                            local o = k * 4
                                            local al = thumb_buf[o + 3] / 255.0
                                            if al > 0.02 then
                                                sr = sr + (thumb_buf[o] / 255.0) * al
                                                sg = sg + (thumb_buf[o + 1] / 255.0) * al
                                                sb = sb + (thumb_buf[o + 2] / 255.0) * al
                                                sw_c = sw_c + al
                                            end
                                        end
                                        if sw_c > 1e-3 then
                                            ar, ag, ab = sr / sw_c, sg / sw_c, sb / sw_c
                                            got_avg = true
                                        end
                                    end
                                end
                                if not got_avg then
                                    if not saved_src then
                                        obj.copybuffer("cache:aul2_pm_tmp_src", "object")
                                        saved_src = true
                                    end
                                    local ok_li, res_li = pcall(obj.load, "image", full)
                                    if ok_li and res_li ~= false and raw_type(obj.getpixeldata) == "function" then
                                        local ok_pd, d, dw, dh = pcall(obj.getpixeldata, "object", "rgba")
                                        if ok_pd and d and ffi and dw and dh and dw > 0 and dh > 0 then
                                            _G._AUL2_PIX_PIN = d
                                            local ok_c, pt = pcall(ffi.cast, "const uint8_t*", d)
                                            if ok_c and pt ~= nil then
                                                if grid>0 then samples=profile(pt,dw,dh,0,0,dw,dh,{}) end
                                                local sr, sg, sb, sw_c = 0.0, 0.0, 0.0, 0.0
                                                for gy = 0, 7 do
                                                    local iy = math_min(dh - 1, math_floor((gy + 0.5) * dh / 8.0))
                                                    for gx = 0, 7 do
                                                        local ix = math_min(dw - 1, math_floor((gx + 0.5) * dw / 8.0))
                                                        local o = (iy * dw + ix) * 4
                                                        local al = pt[o + 3] / 255.0
                                                        if al > 0.02 then
                                                            sr = sr + (pt[o] / 255.0) * al
                                                            sg = sg + (pt[o + 1] / 255.0) * al
                                                            sb = sb + (pt[o + 2] / 255.0) * al
                                                            sw_c = sw_c + al
                                                        end
                                                    end
                                                end
                                                if sw_c > 1e-3 then
                                                    ar, ag, ab = sr / sw_c, sg / sw_c, sb / sw_c
                                                    got_avg = true
                                                end
                                            end
                                            _G._AUL2_PIX_PIN = nil
                                        end
                                    end
                                end
                                if got_avg then
                                    local okL, oka, okb = rgb_to_oklab_fast(ar, ag, ab)
                                    tn = tn + 1
                                    tiles[tn] = { profile=samples, path = full, r = ar, g = ag, b = ab, L = okL, a = oka, bb = okb }
                                    if tn >= t_cap then break end
                                end
                            end
                        end
                        if saved_src then obj.copybuffer("object", "cache:aul2_pm_tmp_src") end
                    end
                end
                if #tiles>0 then
                    local count=0
                    for _ in pairs(_G._AUL2_BUS.pmosaic_cache) do count=count+1 end
                    if count>=8 then _G._AUL2_BUS.pmosaic_cache={} end
                    _G._AUL2_BUS.pmosaic_cache[cache_key] = tiles
                end
            end
        end

        if raw_type(tiles) == "table" and #tiles > 0 then
            local src_ptr, src_pin, pw, ph = nil, nil, w, h
            if ffi and raw_type(obj.getpixeldata) == "function" then
                local ok_pd, d, dw, dh = pcall(obj.getpixeldata, "object", "rgba")
                if ok_pd and d and dw and dh and dw > 0 and dh > 0 then
                    pw, ph = dw, dh
                    local ok_c, pt = pcall(ffi.cast, "const uint8_t*", d)
                    if ok_c and pt ~= nil then
                        src_ptr, src_pin = pt, d
                        _G._AUL2_PIX_PIN = d
                    end
                end
            end
            obj.copybuffer("cache:aul2_pm_org", "object")
            local ts_i = math_max(6, math_floor(t_size))
            local cols = math_max(1, math_floor((w + ts_i - 1) / ts_i))
            local rows = math_max(1, math_floor((h + ts_i - 1) / ts_i))
            local hw, hh = w * 0.5, h * 0.5
            local gap_px = ts_i * gap_r * 0.5
            local n_tiles = #tiles
            local buckets = {}
            for ti = 1, n_tiles do buckets[ti] = {} end
            local grout_verts, gvn = {}, 0
            local sample_buf={}

            for gy = 0, rows - 1 do
                local y0 = gy * ts_i
                local y1 = math_min(h, y0 + ts_i)
                local cy_p = math_min(ph - 1, math_floor(((y0 + y1) * 0.5) * (ph / math_max(h, 1))))
                for gx = 0, cols - 1 do
                    local x0 = gx * ts_i
                    local x1 = math_min(w, x0 + ts_i)
                    local cx_p = math_min(pw - 1, math_floor(((x0 + x1) * 0.5) * (pw / math_max(w, 1))))
                    local r, g, b, a = 0.5, 0.5, 0.5, 1.0
                    if src_ptr ~= nil then
                        if grid>0 then
                            profile(src_ptr,pw,ph,x0*pw/w,y0*ph/h,x1*pw/w,y1*ph/h,sample_buf)
                            a=sample_buf.a
                        else
                            local o = (cy_p * pw + cx_p) * 4
                            r, g, b, a = src_ptr[o] / 255.0, src_ptr[o + 1] / 255.0, src_ptr[o + 2] / 255.0, src_ptr[o + 3] / 255.0
                        end
                    end
                    if a > 0.04 then
                        if gap_px > 0.25 then
                            local pr, pg, pb = gr * a, gg * a, gb * a
                            local gx0, gx1 = x0 - hw, x1 - hw
                            local gy0, gy1 = y0 - hh, y1 - hh
                            grout_verts[gvn + 1] = { gx0, gy0, 0.0, pr, pg, pb, a }
                            grout_verts[gvn + 2] = { gx1, gy0, 0.0, pr, pg, pb, a }
                            grout_verts[gvn + 3] = { gx1, gy1, 0.0, pr, pg, pb, a }
                            grout_verts[gvn + 4] = { gx0, gy1, 0.0, pr, pg, pb, a }
                            gvn = gvn + 4
                        end
                        local best_i, best_d = 1, 1e30
                        if grid>0 and src_ptr~=nil then
                            best_i=match(tiles,sample_buf)
                        elseif use_ok then
                            local cL, ca, cb = rgb_to_oklab_fast(r, g, b)
                            for ti = 1, n_tiles do
                                local tl = tiles[ti]
                                local dL, da, db = cL - tl.L, ca - tl.a, cb - tl.bb
                                local d2 = dL * dL * 1.4 + da * da + db * db
                                if d2 < best_d then best_d = d2; best_i = ti end
                            end
                        else
                            for ti = 1, n_tiles do
                                local tl = tiles[ti]
                                local dr, dg, db = r - tl.r, g - tl.g, b - tl.b
                                local d2 = dr * dr + dg * dg + db * db
                                if d2 < best_d then best_d = d2; best_i = ti end
                            end
                        end
                        local bkt = buckets[best_i]
                        local n = #bkt
                        local qx0 = x0 - hw + gap_px
                        local qx1 = x1 - hw - gap_px
                        local qy0 = y0 - hh + gap_px
                        local qy1 = y1 - hh - gap_px
                        if qx1 > qx0 and qy1 > qy0 then
                            bkt[n + 1] = { qx0, qy0, 0.0, 0.0, 0.0 }
                            bkt[n + 2] = { qx1, qy0, 0.0, 1.0, 0.0 }
                            bkt[n + 3] = { qx1, qy1, 0.0, 1.0, 1.0 }
                            bkt[n + 4] = { qx0, qy1, 0.0, 0.0, 1.0 }
                        end
                    end
                end
            end

            src_ptr, src_pin, _G._AUL2_PIX_PIN = nil, nil, nil
            obj.setoption("drawtarget", "tempbuffer", w, h)
            obj.clearbuffer("tempbuffer", w, h)
            if gvn >= 4 then
                obj.drawpoly(grout_verts, 4)
            end
            for ti = 1, n_tiles do
                local bkt = buckets[ti]
                if #bkt >= 4 then
                    local ok_li, res_li = pcall(obj.load, "image", tiles[ti].path)
                    if ok_li and res_li ~= false then
                        obj.drawpoly(bkt, 4, 1.0)
                    end
                end
            end
            if orig_m > 1e-3 then
                obj.copybuffer("object", "cache:aul2_pm_org")
                obj.draw(0, 0, 0, 1.0, sat01(orig_m))
            end
            obj.copybuffer("object", "tempbuffer")
            obj.setoption("drawtarget", "framebuffer")
            return
        end
        t_mode = 5
    end

    if raw_type(obj.pixelshader) == "function" then
        _ablast(obj, ps_name or "ps_pc_mosaic_art@CinematicPost@Aul2Box_Shader", "object", "object", {
            w, h, t_size, t_mode,
            gap_r, safe_clamp(P.ma_bevel, 0.0, 1.0, 0.45),
            math_floor(safe_clamp(P.ma_quant, 0, 16, 0)), orig_m,
            gr, gg, gb, math_floor(safe_clamp(P.ma_oct, 1, 5, 3)),
            (safe_clamp(P.ma_padd, 0, 1, 0) >= 0.5) and 1.0 or 0.0,
            math_floor(safe_clamp(P.ma_seed, 1, 999999, 404)), 0.0, 0.0
        }, "copy", "clamp")
    end
end

function M.run_bone_ik(obj, P, sync)
    local _abok, _ablib = pcall(require, "aul2box")
    local obj = _abok and _ablib.bind and _ablib.bind(obj) or obj
    local raw_type   = _G.type
    local math_abs   = math.abs
    local math_atan2 = math.atan2
    local math_floor = math.floor
    local math_max   = math.max
    local math_min   = math.min
    local math_sqrt  = math.sqrt
    local RAD2DEG    = 180.0 / math.pi

    local B = package and package.loaded and package.loaded.aul2box
    if type(B) ~= "table" then
        local ok, mod = pcall(require, "aul2box")
        B = ok and type(mod)=="table" and mod or nil
    end

    local function safe_clamp(v, lo, hi, def)
        if raw_type(v) ~= "number" or not (v >= -1e300 and v <= 1e300) then return def end
        if not (v >= lo) then return lo end
        if not (v <= hi) then return hi end
        return v
    end

    local function sat01(x)
        if not (x >= 0.0) then return 0.0 end
        if not (x <= 1.0) then return 1.0 end
        return x
    end

    local function hex_rgb01(col)
        local c = math_floor(safe_clamp(tonumber(col), 0, 16777215, 0))
        return (math_floor(c / 65536) % 256) / 255.0,
               (math_floor(c / 256) % 256) / 255.0,
               (c % 256) / 255.0
    end

    local function push_line_quad(verts, vn, ax, ay, bx, by, half_w, r, g, b, a)
        local dx, dy = bx - ax, by - ay
        local len = math_sqrt(dx * dx + dy * dy)
        if len < 1e-4 then return vn end
        local nx, ny = -dy * (half_w / len), dx * (half_w / len)
        local pr, pg, pb = r * a, g * a, b * a
        verts[vn + 1] = { ax - nx, ay - ny, 0.0, pr, pg, pb, a }
        verts[vn + 2] = { bx - nx, by - ny, 0.0, pr, pg, pb, a }
        verts[vn + 3] = { bx + nx, by + ny, 0.0, pr, pg, pb, a }
        verts[vn + 4] = { ax + nx, ay + ny, 0.0, pr, pg, pb, a }
        return vn + 4
    end

    local function push_quad_col(verts, vn, x0, y0, x1, y1, x2, y2, x3, y3, r, g, b, a)
        local pr, pg, pb = r * a, g * a, b * a
        verts[vn + 1] = { x0, y0, 0.0, pr, pg, pb, a }
        verts[vn + 2] = { x1, y1, 0.0, pr, pg, pb, a }
        verts[vn + 3] = { x2, y2, 0.0, pr, pg, pb, a }
        verts[vn + 4] = { x3, y3, 0.0, pr, pg, pb, a }
        return vn + 4
    end

    local w, h = obj.getpixel()
    if raw_type(w) ~= "number" or raw_type(h) ~= "number" or not (w >= 1 and h >= 1) then return end
    w = math_floor(safe_clamp(w, 1, 8192, 1))
    h = math_floor(safe_clamp(h, 1, 8192, 1))

    local frame = math_floor(safe_clamp(obj.frame, 0, 10000000, 0))
    local nat   = B and B.core() or nil

    _G._AUL2_BUS = _G._AUL2_BUS or {}
    _G._AUL2_BUS.bones = _G._AUL2_BUS.bones or {}

    local role   = math_floor(safe_clamp(P.ik_role, 0, 2, 0))
    local slot   = math_floor(safe_clamp(P.ik_slot, 1, 16, 1))
    local jcount = math_floor(safe_clamp(P.ik_jcnt, 2, 8, 4))
    local tx     = safe_clamp(P.ik_tx, -4000.0, 4000.0, 200.0)
    local ty     = safe_clamp(P.ik_ty, -4000.0, 4000.0, -120.0)
    local tz     = safe_clamp(P.ik_tz, -4000.0, 4000.0, 0.0)
    local ik_w   = safe_clamp(P.ik_wt, 0.0, 100.0, 100.0) * 0.01
    local iters  = math_floor(safe_clamp(P.ik_iter, 1, 32, 12))
    local is_3d  = (safe_clamp(P.ik_3d, 0, 1, 0) >= 0.5)
    local c_idx  = math_floor(safe_clamp(P.ik_cidx, 1, 7, 1))
    local c_t    = sat01(safe_clamp(P.ik_ct, 0.0, 1.0, 0.5))
    local c_rot  = (safe_clamp(P.ik_crot, 0, 1, 1) >= 0.5)
    local c_str  = (safe_clamp(P.ik_cstr, 0, 1, 0) >= 0.5)
    local gr, gg, gb = hex_rgb01(P.ik_gcol)

    if role == 2 then
        local rig = _G._AUL2_BUS.bones[slot]
        if raw_type(rig) ~= "table" or raw_type(rig.bones) ~= "table" or #rig.bones == 0 then return end
        local bn = rig.bones[math_max(1, math_min(#rig.bones, c_idx))]
        local bx = bn.x0 + (bn.x1 - bn.x0) * c_t
        local by = bn.y0 + (bn.y1 - bn.y0) * c_t
        local bz = bn.z0 + (bn.z1 - bn.z0) * c_t
        obj.ox = safe_clamp(obj.ox, -1e5, 1e5, 0.0) + (bx - safe_clamp(obj.x, -1e5, 1e5, 0.0))
        obj.oy = safe_clamp(obj.oy, -1e5, 1e5, 0.0) + (by - safe_clamp(obj.y, -1e5, 1e5, 0.0))
        obj.oz = safe_clamp(obj.oz, -1e5, 1e5, 0.0) + (bz - safe_clamp(obj.z, -1e5, 1e5, 0.0))
        if c_rot then obj.rz = safe_clamp(obj.rz, -1e5, 1e5, 0.0) + bn.rz_deg end
        if c_str and bn.rest_len > 1.0 then obj.zoom = safe_clamp(obj.zoom, 0.01, 100.0, 1.0) * (bn.len / bn.rest_len) end
        return
    end

    local def_j = { -220, 0, 0, -70, -30, 0, 80, 30, 0, 230, 0, 0, 340, 0, 0, 440, 0, 0, 540, 0, 0, 640, 0, 0 }
    local def_sub = {}
    for i = 1, jcount * 3 do def_sub[i] = def_j[i] or 0 end
    if raw_type(obj.setanchor) == "function" then
        pcall(obj.setanchor, "ik_joints", jcount, "xyz", "line", "color", 0x38bdf8, def_sub)
        if is_3d then
            pcall(obj.setanchor, "ik_tx,ik_ty,ik_tz", 0, "xyz", "small", "color", 0xf43f5e)
        else
            pcall(obj.setanchor, "ik_tx,ik_ty", 0, "small", "color", 0xf43f5e)
        end
        if sync then sync() end
        tx = safe_clamp(P.ik_tx, -4000.0, 4000.0, tx)
        ty = safe_clamp(P.ik_ty, -4000.0, 4000.0, ty)
        tz = is_3d and safe_clamp(P.ik_tz, -4000.0, 4000.0, tz) or 0.0
    elseif not is_3d then
        tz = 0.0
    end

    local jsrc = (raw_type(P.ik_joints) == "table" and #P.ik_joints >= jcount * 3) and P.ik_joints or def_sub
    local rest_j, rest_lens = {}, {}
    for i = 1, jcount do
        local b = (i - 1) * 3
        local jx = safe_clamp(tonumber(jsrc[b + 1]), -4000, 4000, def_j[b + 1] or ((i - 1) * 140 - 200))
        local jy = safe_clamp(tonumber(jsrc[b + 2]), -4000, 4000, def_j[b + 2] or 0.0)
        local jz = is_3d and safe_clamp(tonumber(jsrc[b + 3]), -4000, 4000, def_j[b + 3] or 0.0) or 0.0
        rest_j[i] = { jx, jy, jz }
    end
    for i = 1, jcount - 1 do
        local dx, dy, dz = rest_j[i + 1][1] - rest_j[i][1], rest_j[i + 1][2] - rest_j[i][2], rest_j[i + 1][3] - rest_j[i][3]
        rest_lens[i] = math_max(1e-3, math_sqrt(dx * dx + dy * dy + dz * dz))
    end

    local solved = nil
    if nat and raw_type(nat.fabrik_solve) == "function" then
        local flat = {}
        for i = 1, jcount do
            local b = (i - 1) * 3
            flat[b + 1], flat[b + 2], flat[b + 3] = rest_j[i][1], rest_j[i][2], rest_j[i][3]
        end
        local ok_f, res = pcall(nat.fabrik_solve, flat, tx, ty, tz, iters, 1e-4)
        if ok_f and raw_type(res) == "table" and #res >= jcount * 3 then
            solved = {}
            for i = 1, jcount do
                local b = (i - 1) * 3
                solved[i] = { res[b + 1], res[b + 2], res[b + 3] }
            end
        end
    end
    if not solved and B and raw_type(B.fabrik_solve) == "function" then
        solved = B.fabrik_solve(rest_j, { tx, ty, tz }, iters, 1e-3)
    end
    if not solved then
        solved = {}
        local total_l = 0.0
        for i = 1, jcount do solved[i] = { rest_j[i][1], rest_j[i][2], rest_j[i][3] } end
        for i = 1, jcount - 1 do total_l = total_l + rest_lens[i] end
        local root = { rest_j[1][1], rest_j[1][2], rest_j[1][3] }
        local rdx, rdy, rdz = tx - root[1], ty - root[2], tz - root[3]
        local rd = math_sqrt(rdx * rdx + rdy * rdy + rdz * rdz)
        if rd >= total_l then
            local inv = (rd > 1e-6) and (1.0 / rd) or 0.0
            for i = 1, jcount - 1 do
                solved[i + 1][1] = solved[i][1] + rdx * inv * rest_lens[i]
                solved[i + 1][2] = solved[i][2] + rdy * inv * rest_lens[i]
                solved[i + 1][3] = solved[i][3] + rdz * inv * rest_lens[i]
            end
        else
            for _ = 1, iters do
                solved[jcount][1], solved[jcount][2], solved[jcount][3] = tx, ty, tz
                for i = jcount - 1, 1, -1 do
                    local dx, dy, dz = solved[i][1] - solved[i + 1][1], solved[i][2] - solved[i + 1][2], solved[i][3] - solved[i + 1][3]
                    local s = rest_lens[i] / math_max(1e-6, math_sqrt(dx * dx + dy * dy + dz * dz))
                    solved[i][1], solved[i][2], solved[i][3] = solved[i + 1][1] + dx * s, solved[i + 1][2] + dy * s, solved[i + 1][3] + dz * s
                end
                solved[1][1], solved[1][2], solved[1][3] = root[1], root[2], root[3]
                for i = 1, jcount - 1 do
                    local dx, dy, dz = solved[i + 1][1] - solved[i][1], solved[i + 1][2] - solved[i][2], solved[i + 1][3] - solved[i][3]
                    local s = rest_lens[i] / math_max(1e-6, math_sqrt(dx * dx + dy * dy + dz * dz))
                    solved[i + 1][1], solved[i + 1][2], solved[i + 1][3] = solved[i][1] + dx * s, solved[i][2] + dy * s, solved[i][3] + dz * s
                end
            end
        end
    end

    local ox_w = safe_clamp(obj.x, -1e5, 1e5, 0.0) + safe_clamp(obj.ox, -1e5, 1e5, 0.0)
    local oy_w = safe_clamp(obj.y, -1e5, 1e5, 0.0) + safe_clamp(obj.oy, -1e5, 1e5, 0.0)
    local oz_w = safe_clamp(obj.z, -1e5, 1e5, 0.0) + safe_clamp(obj.oz, -1e5, 1e5, 0.0)

    local final_j = {}
    for i = 1, jcount do
        final_j[i] = {
            rest_j[i][1] + (solved[i][1] - rest_j[i][1]) * ik_w,
            rest_j[i][2] + (solved[i][2] - rest_j[i][2]) * ik_w,
            rest_j[i][3] + (solved[i][3] - rest_j[i][3]) * ik_w
        }
    end

    local bones = {}
    for i = 1, jcount - 1 do
        local a, b = final_j[i], final_j[i + 1]
        local dx, dy, dz = b[1] - a[1], b[2] - a[2], b[3] - a[3]
        bones[i] = {
            x0 = a[1] + ox_w, y0 = a[2] + oy_w, z0 = a[3] + oz_w,
            x1 = b[1] + ox_w, y1 = b[2] + oy_w, z1 = b[3] + oz_w,
            len = math_sqrt(dx * dx + dy * dy + dz * dz), rest_len = rest_lens[i],
            rz_deg = (math_abs(dx) + math_abs(dy) > 1e-5) and (math_atan2(dy, dx) * RAD2DEG) or 0.0
        }
    end
    _G._AUL2_BUS.bones[slot] = { joints = final_j, bones = bones, frame = frame, layer = obj.layer or 0 }

    if role == 0 then
        local tw = math_min(8192, math_max(w, w + 240))
        local th = math_min(8192, math_max(h, h + 240))
        obj.setoption("drawtarget", "tempbuffer", tw, th)
        obj.clearbuffer("tempbuffer", tw, th)
        obj.draw(0, 0, 0, 1.0, 1.0)
        local verts, vn = {}, 0
        for i = 1, jcount - 1 do
            local a, b = final_j[i], final_j[i + 1]
            local dx, dy = b[1] - a[1], b[2] - a[2]
            local len = math_max(1e-3, math_sqrt(dx * dx + dy * dy))
            local nx, ny = -dy / len, dx / len
            local mx, my = a[1] + dx * 0.22, a[2] + dy * 0.22
            local bw_d = math_min(14.0, len * 0.14)
            vn = push_quad_col(verts, vn, a[1], a[2], mx + nx * bw_d, my + ny * bw_d, b[1], b[2], mx - nx * bw_d, my - ny * bw_d, gr, gg, gb, 0.85)
        end
        for i = 1, jcount do
            local j = final_j[i]
            local r = (i == 1) and 9.0 or 6.5
            vn = push_quad_col(verts, vn, j[1] - r, j[2] - r, j[1] + r, j[2] - r, j[1] + r, j[2] + r, j[1] - r, j[2] + r, 0.98, 0.99, 1.0, 0.95)
        end
        vn = push_line_quad(verts, vn, tx - 14, ty, tx + 14, ty, 2.0, 0.96, 0.25, 0.37, 0.95)
        vn = push_line_quad(verts, vn, tx, ty - 14, tx, ty + 14, 2.0, 0.96, 0.25, 0.37, 0.95)
        if vn >= 4 then obj.drawpoly(verts, 4) end
        obj.copybuffer("object", "tempbuffer")
        obj.setoption("drawtarget", "framebuffer")
    end
end

-- Shared bar/3D-wave/CQT/chromagram/spectrogram spectrum renderer (D01 dedup for @棒スペクトル & @音声ビジュアライザー)
function M.render_spectrum_bars(obj, G, P)
    local math_abs, math_cos, math_floor = math.abs, math.cos, math.floor
    local math_max, math_min, math_pi, math_sin, math_sqrt = math.max, math.min, math.pi, math.sin, math.sqrt
    local TWO_PI = 2.0 * math_pi
    local DEG2RAD = math_pi / 180.0
    local safe_clamp = P.safe_clamp
    local w, h, mode = P.w, P.h, P.mode
    local vst, pulse, pulse_sc = P.vst, P.pulse, P.pulse_sc
    local eval_palette, sample_bin, rotate_vec = P.eval_palette, P.sample_bin, P.rotate_vec
    local chroma12 = P.chroma12
    local m0_bars, m0_span_w, m0_gap, m0_max_h = P.m0_bars, P.m0_span_w, P.m0_gap, P.m0_max_h
    local m0_led_segs, m0_led_gap = P.m0_led_segs, P.m0_led_gap
    local vis_mirror, vis_peaks, vis_pk_only = P.vis_mirror, P.vis_peaks, P.vis_pk_only
    local m4_cols, m4_rows, m4_height, m4_pitch, m4_yaw = P.m4_cols, P.m4_rows, P.m4_height, P.m4_pitch, P.m4_yaw
    local mir_lay, show_chr, s_cols, s_dir = P.mir_lay, P.show_chr, P.s_cols, P.s_dir
    obj.setoption("drawtarget", "tempbuffer", w, h)
    obj.clearbuffer("tempbuffer", w, h)
    local batch = G.render.color_batch()
    local add_quad = batch.quad
    if mode == 0 then
        local nb = math_floor(safe_clamp(m0_bars, 12, 84, 84))
        local span_w = w * (safe_clamp(m0_span_w, 20, 100, 88) * 0.01)
        local step_x = span_w / nb
        local bar_w  = step_x * (1.0 - safe_clamp(m0_gap, 0, 80, 25) * 0.01)
        local max_h  = h * (safe_clamp(m0_max_h, 10, 90, 42) * 0.01) * pulse_sc
        local base_y = (vis_mirror ~= 0) and 0.0 or (h * 0.25)
        local led_segs = math_floor(safe_clamp(m0_led_segs, 0, 64, 0))
        local led_gap_r = safe_clamp(m0_led_gap, 0.0, 80.0, 22.0) * 0.01
        local pk_only = (vis_peaks ~= 0 and vis_pk_only ~= 0)
        local cell_step = (led_segs > 0) and (max_h / led_segs) or 0.0
        local cell_h = (led_segs > 0) and math_max(1.2, cell_step * (1.0 - led_gap_r)) or 0.0
        for i = 1, nb do
            local u = (i - 1) / math_max(nb - 1, 1)
            local v, pk = sample_bin(vst.smooth84, i, nb), sample_bin(vst.peak84, i, nb)
            local bh, cx = math_max(3.0, v * max_h), -span_w * 0.5 + (i - 0.5) * step_x
            local cr, cg, cb = eval_palette(u)
            local boost, x0, x1 = 1.0 + pulse * 0.45, cx - bar_w * 0.5, cx + bar_w * 0.5
            if not pk_only then
                if led_segs > 0 then
                    local n_lit = math_max(1, math_min(led_segs, math_floor((v * max_h) / math_max(cell_step, 1e-4) + 0.5)))
                    for s = 0, n_lit - 1 do
                        local su = s / math_max(led_segs - 1, 1)
                        local lb = boost * (0.80 + 0.35 * su)
                        local cy1 = base_y - s * cell_step
                        local cy0 = cy1 - cell_h
                        add_quad(x0, cy0, 0, x1, cy0, 0, x1, cy1, 0, x0, cy1, 0, cr * lb, cg * lb, cb * lb, 0.95)
                    end
                    if vis_mirror ~= 0 then
                        local m_step = cell_step * 0.65
                        local m_ch = math_max(1.0, m_step * (1.0 - led_gap_r))
                        for s = 0, n_lit - 1 do
                            local my0 = base_y + 2.0 + s * m_step
                            local my1 = my0 + m_ch
                            add_quad(x0, my0, 0, x1, my0, 0, x1, my1, 0, x0, my1, 0, cr * 0.55, cg * 0.55, cb * 0.55, 0.62)
                        end
                    end
                else
                    add_quad(x0, base_y-bh, 0, x1, base_y-bh, 0, x1, base_y, 0, x0, base_y, 0, cr*boost, cg*boost, cb*boost, 0.95)
                    if vis_mirror ~= 0 then
                        add_quad(x0, base_y+2, 0, x1, base_y+2, 0, x1, base_y+2+bh*0.65, 0, x0, base_y+2+bh*0.65, 0, cr*0.55, cg*0.55, cb*0.55, 0.65)
                    end
                end
            end
            if vis_peaks ~= 0 then
                if led_segs > 0 then
                    local pk_cell = math_max(1, math_min(led_segs, math_floor((pk * max_h) / math_max(cell_step, 1e-4) + 0.5)))
                    local py1 = base_y - pk_cell * cell_step
                    local py0 = py1 - cell_h
                    add_quad(x0, py0, 0, x1, py0, 0, x1, py1, 0, x0, py1, 0, 1, 1, 1, 0.96)
                    if vis_mirror ~= 0 and pk_only then
                        local m_step = cell_step * 0.65
                        local m_ch = math_max(1.0, m_step * (1.0 - led_gap_r))
                        local my0 = base_y + 2.0 + pk_cell * m_step
                        add_quad(x0, my0, 0, x1, my0, 0, x1, my0 + m_ch, 0, x0, my0 + m_ch, 0, cr * 0.75, cg * 0.75, cb * 0.75, 0.65)
                    end
                else
                    local py_raw = pk_only and (pk * max_h + 4.0) or math_max(bh + 4.0, pk * max_h + 4.0)
                    local py, ch = base_y - py_raw, math_max(3.0, bar_w * 0.45)
                    add_quad(x0, py-ch, 0, x1, py-ch, 0, x1, py, 0, x0, py, 0, 1, 1, 1, 0.95)
                    if vis_mirror ~= 0 and pk_only then
                        local my = base_y + 2.0 + py_raw * 0.65
                        add_quad(x0, my, 0, x1, my, 0, x1, my + ch, 0, x0, my + ch, 0, cr * 0.75, cg * 0.75, cb * 0.75, 0.65)
                    end
                end
            end
        end
    elseif mode == 1 then
        local cols = math_floor(safe_clamp(m4_cols, 8, 64, 32))
        local rows = math_floor(safe_clamp(m4_rows, 4, 32, 16))
        local grid_w, grid_d = w * 0.72, h * 0.75
        local q_cam = G.Quat.from_euler(-safe_clamp(m4_pitch, 5, 75, 32)*DEG2RAD, safe_clamp(m4_yaw, -180, 180, 22)*DEG2RAD, 0.0)
        local focal, m4h = math_max(w, h) * 1.15, safe_clamp(m4_height, 20, 500, 180)
        local cam_z = focal * 1.15
        local function proj3(x, y, z)
            local rx, ry, rz = q_cam:rotate_vec(x, y, z)
            local p = focal / math_max(cam_z + rz, 120.0)
            return rx * p, ry * p + h * 0.08, rz
        end
        for r = rows, 1, -1 do
            local hist = vst.history[r] or vst.smooth84
            local vz = ((r-1)/math_max(rows-1, 1) - 0.5) * grid_d
            local df = 1.0 - ((r-1)/math_max(rows, 1)) * 0.68
            local step_x, bar_w, bar_d = grid_w/cols, (grid_w/cols)*0.72, (grid_d/rows)*0.62
            for c = 1, cols do
                local u = (c-1)/math_max(cols-1, 1)
                local u_m = (vis_mirror ~= 0) and (1.0 - math_abs(u*2 - 1)) or u
                local bh = math_max(3.0, sample_bin(hist, math_floor(u_m*(cols-1))+1, cols) * m4h * pulse_sc)
                local vx, cr, cg, cb = -grid_w*0.5 + (c-0.5)*step_x, eval_palette(u_m)
                local a = G.clamp(0.92 * df, 0.15, 0.95)
                local x0, x1, z0, z1 = vx-bar_w*0.5, vx+bar_w*0.5, vz-bar_d*0.5, vz+bar_d*0.5
                local ftlx,ftly,ftlz = proj3(x0,-bh,z0); local ftrx,ftry,ftrz = proj3(x1,-bh,z0)
                local fbrx,fbry,fbrz = proj3(x1,0,z0);   local fblx,fbly,fblz = proj3(x0,0,z0)
                local btlx,btly,btlz = proj3(x0,-bh,z1); local btrx,btry,btrz = proj3(x1,-bh,z1)
                add_quad(ftlx,ftly,ftlz, ftrx,ftry,ftrz, fbrx,fbry,fbrz, fblx,fbly,fblz, cr*0.85, cg*0.85, cb*0.85, a)
                add_quad(btlx,btly,btlz, btrx,btry,btrz, ftrx,ftry,ftrz, ftlx,ftly,ftlz, cr*1.25, cg*1.25, cb*1.25, a)
            end
        end
    elseif mode == 2 then
        local cols = math_floor(safe_clamp(m4_cols, 8, 64, 32))
        local rows = math_floor(safe_clamp(m4_rows, 4, 32, 16))
        local span_w, span_h = w * 0.86, h * 0.70
        local m4h = safe_clamp(m4_height, 20, 500, 180) * 0.72 * pulse_sc
        local yaw_sh = safe_clamp(m4_yaw, -180, 180, 22) * 0.45
        local thick_base = math_max(2.0, h * 0.0055)
        for r = rows, 1, -1 do
            local hist = vst.history[r] or vst.smooth84
            local ru = (r - 1) / math_max(rows - 1, 1)
            local df = 1.0 - ru * 0.74
            local base_y = (0.5 - ru) * span_h * 0.92 + h * 0.08
            local row_scale = 1.0 - ru * 0.22
            local x_off = ru * yaw_sh
            local a_line = G.clamp(0.95 * df, 0.14, 0.96)
            local th_r = math_max(1.2, thick_base * (1.0 - ru * 0.45))
            local px_prev, py_prev = nil, nil
            for c = 1, cols do
                local u = (c - 1) / math_max(cols - 1, 1)
                local u_m = (vis_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
                local amp = sample_bin(hist, math_floor(u_m * (cols - 1)) + 1, cols) * m4h * row_scale
                local px = (u - 0.5) * span_w * row_scale + x_off
                local py = base_y - amp
                if px_prev ~= nil then
                    local cr, cg, cb = eval_palette(u_m)
                    add_quad(px_prev, py_prev, 0, px, py, 0, px, base_y, 0, px_prev, base_y, 0, cr * 0.45, cg * 0.45, cb * 0.45, a_line * 0.28)
                    local dx, dy = px - px_prev, py - py_prev
                    local dl = math_sqrt(dx * dx + dy * dy)
                    if dl > 1e-4 then
                        local nx, ny = (-dy / dl) * th_r, (dx / dl) * th_r
                        local boost = (r == 1) and (1.35 + pulse * 0.4) or (0.95 * df + 0.25)
                        add_quad(px_prev - nx, py_prev - ny, 0, px_prev + nx, py_prev + ny, 0, px + nx, py + ny, 0, px - nx, py - ny, 0, cr * boost, cg * boost, cb * boost, a_line)
                    end
                end
                px_prev, py_prev = px, py
            end
        end
    elseif mode == 3 then
        local cols = math_floor(safe_clamp(m4_cols, 8, 64, 32))
        local rows = math_floor(safe_clamp(m4_rows, 4, 32, 16))
        local grid_w, grid_d = w * 0.78, h * 0.85
        local q_cam = G.Quat.from_euler(-safe_clamp(m4_pitch, 5, 75, 32)*DEG2RAD, safe_clamp(m4_yaw, -180, 180, 22)*DEG2RAD, 0.0)
        local focal, m4h = math_max(w, h) * 1.15, safe_clamp(m4_height, 20, 500, 180) * pulse_sc
        local cam_z = focal * 1.15
        local function proj3(x, y, z)
            local rx, ry, rz = q_cam:rotate_vec(x, y, z)
            local p = focal / math_max(cam_z + rz, 120.0)
            return rx * p, ry * p + h * 0.08, rz
        end
        local px_g, py_g, pz_g = {}, {}, {}
        for r = 1, rows do
            local hist = vst.history[r] or vst.smooth84
            local vz = ((r - 1) / math_max(rows - 1, 1) - 0.5) * grid_d
            for c = 1, cols do
                local u = (c - 1) / math_max(cols - 1, 1)
                local u_m = (vis_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
                local bh = sample_bin(hist, math_floor(u_m * (cols - 1)) + 1, cols) * m4h
                local vx = (u - 0.5) * grid_w
                local idx_g = (r - 1) * cols + c
                px_g[idx_g], py_g[idx_g], pz_g[idx_g] = proj3(vx, -bh, vz)
            end
        end
        local rib_hw = math_max(1.2, h * 0.0028)
        for r = rows - 1, 1, -1 do
            local df = 1.0 - ((r - 1) / math_max(rows, 1)) * 0.65
            local fa = G.clamp(0.42 * df, 0.08, 0.48)
            local la = G.clamp(0.92 * df, 0.16, 0.96)
            for c = 1, cols - 1 do
                local i00 = (r - 1) * cols + c
                local i10 = i00 + 1
                local i01 = r * cols + c
                local i11 = i01 + 1
                local u = (c - 0.5) / math_max(cols - 1, 1)
                local u_m = (vis_mirror ~= 0) and (1.0 - math_abs(u * 2.0 - 1.0)) or u
                local cr, cg, cb = eval_palette(u_m)
                add_quad(px_g[i00], py_g[i00], pz_g[i00], px_g[i10], py_g[i10], pz_g[i10], px_g[i11], py_g[i11], pz_g[i11], px_g[i01], py_g[i01], pz_g[i01], cr * 0.78, cg * 0.78, cb * 0.78, fa)
                local dx, dy = px_g[i10] - px_g[i00], py_g[i10] - py_g[i00]
                local dl = math_sqrt(dx * dx + dy * dy)
                if dl > 1e-4 then
                    local nx, ny = (-dy / dl) * rib_hw, (dx / dl) * rib_hw
                    add_quad(px_g[i00] - nx, py_g[i00] - ny, 0, px_g[i00] + nx, py_g[i00] + ny, 0, px_g[i10] + nx, py_g[i10] + ny, 0, px_g[i10] - nx, py_g[i10] - ny, 0, cr * 1.35, cg * 1.35, cb * 1.35, la)
                end
            end
        end
    elseif mode == 4 then
        local bins84 = vst.smooth84
        if mir_lay == 0 then
            local span_w = w * 0.88
            local step_x = span_w / 84.0
            local bar_w  = step_x * 0.72
            local max_h  = h * 0.36
            local base_y = h * 0.14
            for i = 1, 84 do
                local v = bins84[i] or 0.0
                local bh = math_max(3.0, v * max_h * (1.0 + pulse * 0.25) * pulse_sc)
                local cx = -span_w * 0.5 + (i - 0.5) * step_x
                local cr, cg, cb = eval_palette((i - 1) / 83.0)
                local boost = 1.0 + pulse * 0.55
                add_quad(cx - bar_w * 0.5, base_y - bh, 0, cx + bar_w * 0.5, base_y - bh, 0,
                         cx + bar_w * 0.5, base_y,      0, cx - bar_w * 0.5, base_y,      0,
                         cr * boost, cg * boost, cb * boost, 0.95)
                if vis_mirror ~= 0 then
                    add_quad(cx - bar_w * 0.5, base_y + 3, 0, cx + bar_w * 0.5, base_y + 3, 0,
                             cx + bar_w * 0.5, base_y + 3 + bh * 0.35, 0, cx - bar_w * 0.5, base_y + 3 + bh * 0.35, 0,
                             cr * 0.45, cg * 0.45, cb * 0.45, 0.55)
                end
            end
        elseif mir_lay == 1 then
            local r_in = math_min(w, h) * (0.18 + pulse * 0.04) * pulse_sc
            local r_max = math_min(w, h) * 0.24
            local da = TWO_PI / 84.0
            for i = 1, 84 do
                local a0 = (i - 1) * da - math_pi * 0.5
                local a1 = a0 + da * 0.76
                local r_out = r_in + math_max(4.0, (bins84[i] or 0.0) * r_max)
                local cr, cg, cb = eval_palette((i - 1) / 83.0)
                local boost = 1.0 + pulse * 0.6
                add_quad(
                    math_cos(a0) * r_in,  math_sin(a0) * r_in,  0,
                    math_cos(a1) * r_in,  math_sin(a1) * r_in,  0,
                    math_cos(a1) * r_out, math_sin(a1) * r_out, 0,
                    math_cos(a0) * r_out, math_sin(a0) * r_out, 0,
                    cr * boost, cg * boost, cb * boost, 0.95
                )
                if vis_mirror ~= 0 then
                    local r_neg = math_max(12.0, r_in - math_max(3.0, (bins84[i] or 0.0) * r_max * 0.35))
                    add_quad(
                        math_cos(a0) * r_neg, math_sin(a0) * r_neg, 0,
                        math_cos(a1) * r_neg, math_sin(a1) * r_neg, 0,
                        math_cos(a1) * r_in,  math_sin(a1) * r_in,  0,
                        math_cos(a0) * r_in,  math_sin(a0) * r_in,  0,
                        cr * 0.55, cg * 0.55, cb * 0.55, 0.55
                    )
                end
            end
        else
            local r_base = math_min(w, h) * 0.08 * pulse_sc
            local r_step = math_min(w, h) * 0.052
            for i = 1, 84 do
                local oct = math_floor((i - 1) / 12)
                local pc  = (i - 1) % 12
                local ang = (pc / 12.0) * TWO_PI - math_pi * 0.5 + oct * 0.04
                local rr  = r_base + oct * r_step + pc * (r_step / 12.0)
                local bv  = bins84[i] or 0.0
                local thick = 4.0 + bv * r_step * 1.15
                local a0, a1 = ang - 0.19, ang + 0.19
                local cr, cg, cb = eval_palette((i - 1) / 83.0)
                local boost = 1.0 + bv * 0.9 + pulse * 0.4
                add_quad(
                    math_cos(a0) * (rr - thick * 0.5), math_sin(a0) * (rr - thick * 0.5), 0,
                    math_cos(a1) * (rr - thick * 0.5), math_sin(a1) * (rr - thick * 0.5), 0,
                    math_cos(a1) * (rr + thick * 0.5), math_sin(a1) * (rr + thick * 0.5), 0,
                    math_cos(a0) * (rr + thick * 0.5), math_sin(a0) * (rr + thick * 0.5), 0,
                    cr * boost, cg * boost, cb * boost, 0.95
                )
                if vis_mirror ~= 0 then
                    local ma0, ma1 = a0 + math_pi, a1 + math_pi
                    add_quad(
                        math_cos(ma0) * (rr - thick * 0.4), math_sin(ma0) * (rr - thick * 0.4), 0,
                        math_cos(ma1) * (rr - thick * 0.4), math_sin(ma1) * (rr - thick * 0.4), 0,
                        math_cos(ma1) * (rr + thick * 0.4), math_sin(ma1) * (rr + thick * 0.4), 0,
                        math_cos(ma0) * (rr + thick * 0.4), math_sin(ma0) * (rr + thick * 0.4), 0,
                        cr * 0.55, cg * 0.55, cb * 0.55, 0.52
                    )
                end
            end
        end
        if show_chr then
            local cy = (mir_lay == 0) and (-h * 0.24) or 0.0
            local r0 = math_min(w, h) * ((mir_lay == 0) and 0.09 or 0.11) * (1.0 + pulse * 0.18)
            local da = TWO_PI / 12.0
            for c = 1, 12 do
                local v = chroma12[c] or 0.0
                local a0 = (c - 1) * da - math_pi * 0.5
                local a1 = a0 + da * 0.82
                local r1_ = r0 + 6.0 + v * math_min(w, h) * 0.08
                local cr, cg, cb = eval_palette((c - 1) / 11.0)
                local boost = 1.1 + pulse * 0.5
                add_quad(
                    math_cos(a0) * r0,  cy + math_sin(a0) * r0,  0,
                    math_cos(a1) * r0,  cy + math_sin(a1) * r0,  0,
                    math_cos(a1) * r1_, cy + math_sin(a1) * r1_, 0,
                    math_cos(a0) * r1_, cy + math_sin(a0) * r1_, 0,
                    cr * boost, cg * boost, cb * boost, 0.90
                )
            end
        end
    elseif mode == 5 then
        local bins84 = vst.smooth84
        if vis_mirror ~= 0 then
            local r_in = math_min(w, h) * 0.13 * (1.0 + pulse * 0.16) * pulse_sc
            local r_ch = math_min(w, h) * 0.14
            local da = TWO_PI / 12.0
            for c = 1, 12 do
                local v = chroma12[c] or 0.0
                local a0 = (c - 1) * da - math_pi * 0.5
                local a1 = a0 + da * 0.84
                local cr, cg, cb = eval_palette((c - 1) / 11.0)
                local boost = 1.1 + pulse * 0.5
                local r_out = r_in + 8.0 + v * r_ch
                for ss = 0, 3 do
                    local sa0 = a0 + (a1 - a0) * (ss * 0.25)
                    local sa1 = a0 + (a1 - a0) * ((ss + 1) * 0.25)
                    add_quad(
                        math_cos(sa0) * r_in,  math_sin(sa0) * r_in,  0,
                        math_cos(sa1) * r_in,  math_sin(sa1) * r_in,  0,
                        math_cos(sa1) * r_out, math_sin(sa1) * r_out, 0,
                        math_cos(sa0) * r_out, math_sin(sa0) * r_out, 0,
                        cr * boost, cg * boost, cb * boost, 0.94
                    )
                end
                local oct_base = r_in + r_ch + 14.0
                local oct_step = math_min(w, h) * 0.025
                for oct = 0, 6 do
                    local bv = bins84[oct * 12 + c] or 0.0
                    local ri = oct_base + oct * oct_step
                    local ro = ri + math_max(2.5, (oct_step - 3.0) * G.clamp(0.2 + bv * 0.95, 0.15, 1.15))
                    local av = G.clamp(0.18 + bv * 0.82, 0.12, 0.95)
                    for ss = 0, 2 do
                        local sa0 = a0 + (a1 - a0) * (ss / 3.0)
                        local sa1 = a0 + (a1 - a0) * ((ss + 1) / 3.0)
                        add_quad(
                            math_cos(sa0) * ri, math_sin(sa0) * ri, 0,
                            math_cos(sa1) * ri, math_sin(sa1) * ri, 0,
                            math_cos(sa1) * ro, math_sin(sa1) * ro, 0,
                            math_cos(sa0) * ro, math_sin(sa0) * ro, 0,
                            cr * (0.85 + bv * 0.8), cg * (0.85 + bv * 0.8), cb * (0.85 + bv * 0.8), av
                        )
                    end
                end
            end
        else
            local span_w = w * 0.82
            local step_x = span_w / 12.0
            local bar_w  = step_x * 0.72
            local max_h  = h * 0.56 * pulse_sc
            local base_y = h * 0.30
            for c = 1, 12 do
                local v = chroma12[c] or 0.0
                local bh = math_max(6.0, v * max_h * (1.0 + pulse * 0.22))
                local cx = -span_w * 0.5 + (c - 0.5) * step_x
                local cr, cg, cb = eval_palette((c - 1) / 11.0)
                local boost = 1.05 + pulse * 0.5
                local x0, x1 = cx - bar_w * 0.5, cx + bar_w * 0.5
                add_quad(x0, base_y - bh, 0, x1, base_y - bh, 0, x1, base_y, 0, x0, base_y, 0, cr * boost, cg * boost, cb * boost, 0.94)
                add_quad(x0, base_y + 4, 0, x1, base_y + 4, 0, x1, base_y + 4 + bh * 0.25, 0, x0, base_y + 4 + bh * 0.25, 0, cr * 0.45, cg * 0.45, cb * 0.45, 0.52)
            end
        end
    else
        local ncols = s_cols
        local span_w, span_h = w * 0.90, h * 0.84
        if s_dir == 0 then
            local cw = span_w / ncols
            local bh = span_h / 84.0
            for tc = 1, ncols do
                local snap = vst.history[tc]
                if snap then
                    local x1 = span_w * 0.5 - (tc - 1) * cw
                    local x0 = x1 - cw * 0.94
                    local age_f = 1.0 - ((tc - 1) / math_max(ncols, 1)) * 0.45
                    local lead_boost = (tc == 1) and (1.25 + pulse * 0.45) or 1.0
                    for b = 1, 84 do
                        local amp = snap[b] or 0.0
                        if amp > 0.025 then
                            local u = (b - 1) / 83.0
                            local y1 = span_h * 0.5 - (b - 1) * bh
                            local y0 = y1 - bh * 0.92
                            local cr, cg, cb = eval_palette(u)
                            local inten = G.clamp(amp * 1.15, 0.0, 1.8) * lead_boost
                            local a = G.clamp(amp * 1.1 * age_f, 0.06, 0.96)
                            add_quad(x0, y0, 0, x1, y0, 0, x1, y1, 0, x0, y1, 0, cr * inten, cg * inten, cb * inten, a)
                        end
                    end
                end
            end
        else
            local ch = span_h / ncols
            local bw = span_w / 84.0
            for tr = 1, ncols do
                local snap = vst.history[tr]
                if snap then
                    local y1 = span_h * 0.5 - (tr - 1) * ch
                    local y0 = y1 - ch * 0.94
                    local age_f = 1.0 - ((tr - 1) / math_max(ncols, 1)) * 0.45
                    local lead_boost = (tr == 1) and (1.25 + pulse * 0.45) or 1.0
                    for b = 1, 84 do
                        local amp = snap[b] or 0.0
                        if amp > 0.025 then
                            local u = (b - 1) / 83.0
                            local x0 = -span_w * 0.5 + (b - 1) * bw
                            local x1 = x0 + bw * 0.92
                            local cr, cg, cb = eval_palette(u)
                            local inten = G.clamp(amp * 1.15, 0.0, 1.8) * lead_boost
                            local a = G.clamp(amp * 1.1 * age_f, 0.06, 0.96)
                            add_quad(x0, y0, 0, x1, y0, 0, x1, y1, 0, x0, y1, 0, cr * inten, cg * inten, cb * inten, a)
                        end
                    end
                end
            end
        end
    end
    return batch
end

return M
