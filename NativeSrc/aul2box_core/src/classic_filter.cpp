#include "aul2box_common.hpp"

namespace sgfx {
namespace {
using Image = std::vector<PIXEL_RGBA>;
uint8_t rounded(double v) { return static_cast<uint8_t>(std::clamp(v + 0.5, 0., 255.)); }

// Exact channel medians, replicated borders. A pair of 4-bit histograms
// bounds each rank lookup to 32 probes, independent of the kernel area.
template <bool Alpha> struct MedianWindow {
    int fine[4][256]{}, coarse[4][16]{};
    void update(const PIXEL_RGBA &px, int d) {
        const int values[] = {px.r, px.g, px.b, px.a};
        for (int c = 0; c < (Alpha ? 4 : 3); ++c) {
            fine[c][values[c]] += d;
            coarse[c][values[c] >> 4] += d;
        }
    }
    uint8_t rank(int c, int k) const {
        int group = 0;
        while (group < 15 && k >= coarse[c][group])
            k -= coarse[c][group++];
        int j = group << 4;
        while (j < 255 && k >= fine[c][j])
            k -= fine[c][j++];
        return static_cast<uint8_t>(j);
    }
};
template <bool Alpha> void median_rgb(const Image &src, PIXEL_RGBA *dst, int w, int h, int rad) {
    const int mid = (2 * rad + 1) * (2 * rad + 1) / 2;
    g_pool.parallel_for(h, 4, [&](int from, int to) {
        for (int y = from; y < to; ++y) {
            MedianWindow<Alpha> win;
            auto column = [&](int x, int d) {
                x = std::clamp(x, 0, w - 1);
                for (int j = y - rad; j <= y + rad; ++j)
                    win.update(src[static_cast<size_t>(std::clamp(j, 0, h - 1)) * w + x], d);
            };
            for (int i = -rad; i <= rad; ++i)
                column(i, 1);
            for (int x = 0; x < w; ++x) {
                if (x) {
                    column(x - rad - 1, -1);
                    column(x + rad, 1);
                }
                const auto i = static_cast<size_t>(y) * w + x;
                dst[i] = {win.rank(0, mid), win.rank(1, mid), win.rank(2, mid),
                          Alpha ? win.rank(3, mid) : src[i].a};
            }
        }
    });
}

// Coefficients of (1+z)^(2r-order) (z-1)^order.
std::array<double, 9> kernel(int radius, int order) {
    std::array<double, 9> k{1};
    for (int i = 0; i < 2 * radius; ++i) {
        const int sign = i < order ? -1 : 1;
        for (int j = i + 1; j > 0; --j)
            k[j] = sign * k[j] + k[j - 1];
        k[0] *= sign;
    }
    return k;
}
void derivative(const Image &src, PIXEL_RGBA *dst, int w, int h, int r, bool lap, bool rgb, bool use_x, bool use_y,
                double gain, double offset) {
    const auto k = kernel(r, 0), d = kernel(r, 1), dd = kernel(r, 2);
    const double scale = gain / std::ldexp(1., 4 * (r - 1));
    g_pool.parallel_for(h, 8, [&](int from, int to) {
        for (int y = from; y < to; ++y)
            for (int x = 0; x < w; ++x) {
                double sum[3][2]{};
                for (int b = 0; b <= 2 * r; ++b)
                    for (int a = 0; a <= 2 * r; ++a) {
                        const auto px = src[static_cast<size_t>(std::clamp(y + b - r, 0, h - 1)) * w +
                                            std::clamp(x + a - r, 0, w - 1)];
                        const double vx = (lap ? dd[a] : d[a]) * k[b], vy = k[a] * (lap ? dd[b] : d[b]);
                        const double v[] = {rgb ? double(px.r) : 0.299 * px.r + 0.587 * px.g + 0.114 * px.b,
                                            double(px.g), double(px.b)};
                        for (int c = 0; c < (rgb ? 3 : 1); ++c) {
                            if (lap || use_x)
                                sum[c][0] += vx * v[c];
                            if (lap || use_y)
                                sum[c][1] += vy * v[c];
                        }
                    }
                auto value = [&](int c) {
                    const auto &t = sum[rgb ? c : 0];
                    const double magnitude = lap ? std::abs(t[0] + t[1]) : std::hypot(t[0], t[1]);
                    return rounded(magnitude * scale + offset);
                };
                const auto i = static_cast<size_t>(y) * w + x;
                dst[i] = {value(0), value(1), value(2), src[i].a};
            }
    });
}

// OpenCV 3 compatibility. Match CV_8U saturation and BORDER_REFLECT_101,
// including the case where the aperture exceeds an image dimension.
uint8_t even_byte(double x) { return static_cast<uint8_t>(std::nearbyint(std::clamp(x, 0., 255.))); }
int mirror(int i, int n) {
    if (n < 2)
        return 0;
    const int period = 2 * n - 2;
    i = std::abs(i) % period;
    return i < n ? i : period - i;
}
int gray(PIXEL_RGBA p) { return (4899 * p.r + 9617 * p.g + 1868 * p.b + 8192) >> 14; }
int component(PIXEL_RGBA p, int c) { return c == 0 ? p.r : c == 1 ? p.g : c == 2 ? p.b : c == 3 ? p.a : gray(p); }
// Scale each filter tap before accumulation. Post-scaling an integer sum
// changes ties at half-integers for non-binary scale factors.
#pragma float_control(precise, on, push)
uint8_t fractional_derivative(const Image &src, int w, int h, int x, int y, int c, int r,
                              const std::array<double, 9> &smooth, const std::array<double, 9> &d, bool lap,
                              bool dx, bool dy, float scale, float bias) {
    float row[7]{};
    float total = bias;
    for (int j = 0; j <= 2 * r; ++j) {
        const auto *line = src.data() + static_cast<size_t>(mirror(y + j - r, h)) * w;
        for (int k = 0; k <= 2 * r; ++k) {
            const int value = component(line[mirror(x + k - r, w)], c);
            if (lap) {
                const int factor = (j == 1 && k == 1) ? -4 : 1;
                const bool cross = smooth[1] == 1;
                const bool active = (j == 1 && k == 1) || (cross ? (j == 1 || k == 1) : (j != 1 && k != 1));
                if (active)
                    total += value * (scale * (cross ? 1 : 2) * factor);
            } else {
                row[j] += value * (dx ? float(d[k]) : float(smooth[k]) * scale);
            }
        }
    }
    if (!lap) {
        const float factor = dx ? scale : 1.f;
        if (!dy)
            total += row[r] * (float(smooth[r]) * factor);
        for (int j = 1; j <= r; ++j)
            total += (dy ? row[r + j] - row[r - j] : row[r + j] + row[r - j]) *
                     (float(dy ? d[r + j] : smooth[r + j]) * factor);
    }
    return even_byte(total);
}
#pragma float_control(pop)
void classic_derivative(const Image &src, PIXEL_RGBA *dst, int w, int h, int size, bool lap, bool rgb, bool dx,
                        bool dy, double gain, double bias) {
    const int r = std::max(size - 1, 1);
    auto smooth = kernel(r, 0);
    if (size == 1)
        smooth = {0, 1, 0};
    const auto d = kernel(r, 1), dd = kernel(r, 2);
    int weights[7][7]{};
    for (int b = 0; b <= 2 * r; ++b)
        for (int a = 0; a <= 2 * r; ++a) {
            weights[b][a] = static_cast<int>(lap ? dd[a] * smooth[b] + smooth[a] * dd[b]
                                                 : (dx ? d[a] : smooth[a]) * (dy ? d[b] : smooth[b]));
        }
    g_pool.parallel_for(h, 8, [&](int first, int last) {
        for (int y = first; y < last; ++y)
            for (int x = 0; x < w; ++x) {
                if ((!lap || size <= 2) && gain * 16 != std::floor(gain * 16)) {
                    uint8_t value = 0;
                    for (int c = 0; c < (rgb ? 3 : 1); ++c)
                        value |= fractional_derivative(src, w, h, x, y, rgb ? c : 4, r, smooth, d, lap, dx, dy,
                                                       float(gain), float(bias));
                    dst[static_cast<size_t>(y) * w + x] = {value, value, value, value};
                    continue;
                }
                int sums[3]{};
                for (int b = 0; b <= 2 * r; ++b) {
                    const auto *row = src.data() + static_cast<size_t>(mirror(y + b - r, h)) * w;
                    for (int a = 0; a <= 2 * r; ++a) {
                        const int k = weights[b][a];
                        const auto p = row[mirror(x + a - r, w)];
                        if (rgb) {
                            sums[0] += k * p.r;
                            sums[1] += k * p.g;
                            sums[2] += k * p.b;
                        } else
                            sums[0] += k * gray(p);
                    }
                }
                uint8_t v = 0;
                for (int c = 0; c < (rgb ? 3 : 1); ++c)
                    v |= even_byte(sums[c] * static_cast<float>(gain) + static_cast<float>(bias));
                dst[static_cast<size_t>(y) * w + x] = {v, v, v, v};
            }
    });
}

std::vector<float> gaussian(int radius, double sigma) {
    if (sigma <= 0) {
        if (radius == 0)
            return {1};
        if (radius == 1)
            return {.25f, .5f, .25f};
        if (radius == 2)
            return {.0625f, .25f, .375f, .25f, .0625f};
        if (radius == 3)
            return {2 / 64.f, 7 / 64.f, 14 / 64.f, 18 / 64.f, 14 / 64.f, 7 / 64.f, 2 / 64.f};
        sigma = .3 * (radius - 1) + .8;
    }
    std::vector<float> k(2 * radius + 1);
    double sum = 0;
    for (int i = -radius; i <= radius; ++i) {
        k[i + radius] = static_cast<float>(std::exp(-.5 * i * i / (sigma * sigma)));
        sum += k[i + radius];
    }
    for (auto &v : k)
        v = static_cast<float>(v / sum);
    return k;
}

// Channel-at-a-time, with one float plane shared by the horizontal and
// vertical passes. Integer box sums stay exact until the final division.
void blur_legacy(const Image &src, PIXEL_RGBA *dst, int w, int h, int nx, int ny, bool gauss, double sx, double sy,
                 bool norm, bool adaptive = false, int bias = 0, bool inv = false) {
    const auto kx = gauss ? gaussian(nx / 2, sx) : std::vector<float>{};
    const auto ky = gauss ? gaussian(ny / 2, sy > 0 ? sy : sx) : std::vector<float>{};
    // OpenCV 3 rounds each coefficient separately to Q8, without
    // correcting the sum. Round the two-pass result only once, at Q16.
    std::vector<int> tmp(src.size());
    auto quant = [](float v) { return static_cast<int>(std::nearbyint(v * 256)); };
    std::vector<int> qx(kx.size()), qy(ky.size());
    std::transform(kx.begin(), kx.end(), qx.begin(), quant);
    std::transform(ky.begin(), ky.end(), qy.begin(), quant);
    auto edge = [&](int i, int len) { return adaptive ? std::clamp(i, 0, len - 1) : mirror(i, len); };
    for (int c = adaptive ? 4 : 0; c < (adaptive ? 5 : 4); ++c) {
        g_pool.parallel_for(h, 8, [&](int first, int last) {
            for (int y = first; y < last; ++y) {
                const auto off = static_cast<size_t>(y) * w;
                auto get = [&](int x) { return component(src[off + edge(x, w)], c); };
                int sum = 0;
                if (!gauss)
                    for (int k = 0; k < nx; ++k)
                        sum += get(k - nx / 2);
                for (int x = 0; x < w; ++x) {
                    if (gauss) {
                        int v = 0;
                        for (int k = 0; k < nx; ++k)
                            v += qx[k] * get(x + k - nx / 2);
                        tmp[off + x] = v;
                    } else {
                        tmp[off + x] = sum;
                        sum += get(x + nx - nx / 2) - get(x - nx / 2);
                    }
                }
            }
        });
        g_pool.parallel_for(w, 16, [&](int first, int last) {
            for (int x = first; x < last; ++x) {
                auto get = [&](int y) { return tmp[static_cast<size_t>(edge(y, h)) * w + x]; };
                int sum = 0;
                if (!gauss)
                    for (int k = 0; k < ny; ++k)
                        sum += static_cast<int>(get(k - ny / 2));
                for (int y = 0; y < h; ++y) {
                    const auto i = static_cast<size_t>(y) * w + x;
                    uint8_t v;
                    if (gauss) {
                        int s = 0;
                        for (int k = 0; k < ny; ++k)
                            s += qy[k] * get(y + k - ny / 2);
                        // Small symmetric kernels use the nearest-even SIMD path.
                        v = (ny <= 7 && nx <= 7) ? even_byte(s / 65536.)
                                                 : static_cast<uint8_t>(std::min(255, (s + 32768) >> 16));
                    } else {
                        v = even_byte(norm ? double(sum) / (nx * ny) : sum);
                        sum += static_cast<int>(get(y + ny - ny / 2) - get(y - ny / 2));
                    }
                    if (adaptive) {
                        v = ((gray(src[i]) > v - bias) != inv) ? 255 : 0;
                        dst[i] = {v, v, v, src[i].a};
                    } else {
                        switch (c) {
                        case 0:
                            dst[i].r = v;
                            break;
                        case 1:
                            dst[i].g = v;
                            break;
                        case 2:
                            dst[i].b = v;
                            break;
                        default:
                            dst[i].a = v;
                        }
                    }
                }
            }
        });
    }
}
void threshold_legacy(const Image &src, PIXEL_RGBA *dst, int mode, bool otsu, int t) {
    if (otsu) {
        size_t hist[256]{};
        double total = 0;
        for (auto p : src) {
            const int v = gray(p);
            ++hist[v];
            total += v;
        }
        double best = 0, part = 0, n = 0;
        t = 0;
        for (int v = 0; v < 256; ++v) {
            part += double(hist[v]) * v;
            n += double(hist[v]);
            const double m = double(src.size()) - n;
            if (!n || !m)
                continue;
            const double dif = part / n - (total - part) / m;
            const double variance = n * m * dif * dif;
            if (variance > best) {
                best = variance;
                t = v;
            }
        }
    }
    for (size_t i = 0; i < src.size(); ++i) {
        const int x = gray(src[i]);
        const int values[] = {x > t ? 255 : 0, x > t ? 0 : 255, std::min(x, t), x > t ? x : 0, x > t ? 0 : x};
        const auto v = static_cast<uint8_t>(values[mode]);
        dst[i] = {v, v, v, src[i].a};
    }
}

void canny_legacy(const Image &src, PIXEL_RGBA *dst, int w, int h, int r, bool rgb, int low, int high) {
    if (low > high)
        std::swap(low, high);
    const auto d = kernel(r, 1), s = kernel(r, 0);
    struct Gradient {
        int16_t x, y;
        int mag;
    };
    std::vector<Gradient> grad(src.size());
    std::vector<uint8_t> marks(src.size());
    std::vector<size_t> stack;
    std::fill_n(dst, src.size(), PIXEL_RGBA{});
    for (int c = 0; c < (rgb ? 3 : 1); ++c) {
        g_pool.parallel_for(h, 4, [&](int first, int last) {
            for (int y = first; y < last; ++y)
                for (int x = 0; x < w; ++x) {
                    int gx = 0, gy = 0;
                    for (int j = 0; j <= 2 * r; ++j) {
                        auto row = src.data() + static_cast<size_t>(std::clamp(y + j - r, 0, h - 1)) * w;
                        for (int k = 0; k <= 2 * r; ++k) {
                            const int v = component(row[std::clamp(x + k - r, 0, w - 1)], rgb ? c : 4);
                            gx += v * static_cast<int>(s[j] * d[k]);
                            gy += v * static_cast<int>(s[k] * d[j]);
                        }
                    }
                    gx = std::clamp(gx, -32768, 32767);
                    gy = std::clamp(gy, -32768, 32767);
                    grad[static_cast<size_t>(y) * w + x] = {static_cast<int16_t>(gx), static_cast<int16_t>(gy),
                                                            std::abs(gx) + std::abs(gy)};
                }
        });
        auto mag = [&](int x, int y) {
            return x < 0 || y < 0 || x >= w || y >= h ? 0 : grad[static_cast<size_t>(y) * w + x].mag;
        };
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const auto i = static_cast<size_t>(y) * w + x;
                const auto g = grad[i];
                marks[i] = 0;
                if (g.mag <= low)
                    continue;
                const int64_t dx = std::abs(int(g.x)), dy = int64_t(std::abs(int(g.y))) << 15;
                const int sign = (g.x ^ g.y) < 0 ? -1 : 1;
                // The legacy implementation evaluates tan(67.5 degrees)
                // in signed Q15 with a 32-bit product, including wrap at large gx.
                const bool keep = dy < dx * 13573 ? g.mag > mag(x - 1, y) && g.mag >= mag(x + 1, y)
                                  : dy > static_cast<int32_t>(dx * (13573 + 65536))
                                      ? g.mag > mag(x, y - 1) && g.mag >= mag(x, y + 1)
                                      : g.mag > mag(x - sign, y - 1) && g.mag > mag(x + sign, y + 1);
                if (!keep)
                    continue;
                marks[i] = g.mag > high ? 2 : 1;
                if (marks[i] == 2)
                    stack.push_back(i);
            }
        while (!stack.empty()) {
            const size_t i = stack.back();
            stack.pop_back();
            dst[i] = {255, 255, 255, 255};
            const int x = static_cast<int>(i % w), y = static_cast<int>(i / w);
            for (int j = std::max(0, y - 1); j <= std::min(h - 1, y + 1); ++j)
                for (int k = std::max(0, x - 1); k <= std::min(w - 1, x + 1); ++k) {
                    const size_t a = static_cast<size_t>(j) * w + k;
                    if (marks[a] == 1) {
                        marks[a] = 2;
                        stack.push_back(a);
                    }
                }
        }
    }
}

int distance2(const PIXEL_RGBA &a, const PIXEL_RGBA &b) {
    const int r = a.r - b.r, g = a.g - b.g, b0 = a.b - b.b;
    return r * r + g * g + b0 * b0;
}

// The old filter seeds each finer level with the expanded coarse image.
// Revisit only a one-pixel dilation of the coarse color discontinuities.
void shift_pyramid(const Image &src, PIXEL_RGBA *dst, int w, int h, double radius, int color, int level) {
    const int limit = color * color;
    const int pw = (w + 1) / 2, ph = (h + 1) / 2;
    Image coarse;
    std::vector<uint8_t> revisit;
    if (level > 0 && w > 1 && h > 1) {
        Image small(static_cast<size_t>(pw) * ph);
        coarse.resize(small.size());
        constexpr int k[] = {1, 4, 6, 4, 1};
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x) {
                int r = 0, g = 0, b = 0;
                for (int v = -2; v <= 2; ++v)
                    for (int u = -2; u <= 2; ++u) {
                        const auto px = src[static_cast<size_t>(mirror(2 * y + v, h)) * w + mirror(2 * x + u, w)];
                        const int weight = k[u + 2] * k[v + 2];
                        r += weight * px.r;
                        g += weight * px.g;
                        b += weight * px.b;
                    }
                small[static_cast<size_t>(y) * pw + x] = {uint8_t((r + 128) >> 8), uint8_t((g + 128) >> 8),
                                                          uint8_t((b + 128) >> 8), 255};
            }
        shift_pyramid(small, coarse.data(), pw, ph, std::max(radius * .5, 1.), color, level - 1);
        revisit.resize(src.size());
        for (int y = 1; y < ph - 1; ++y)
            for (int x = 1; x < pw - 1; ++x) {
                const auto px = coarse[static_cast<size_t>(y) * pw + x];
                bool edge = false;
                for (int v = -1; v <= 1; ++v)
                    for (int u = -1; u <= 1; ++u)
                        if (distance2(px, coarse[static_cast<size_t>(y + v) * pw + x + u]) > std::max(limit, 16))
                            edge = true;
                if (edge)
                    for (int v = 2 * y - 2; v <= 2 * y; ++v)
                        for (int u = 2 * x - 2; u <= 2 * x; ++u)
                            revisit[static_cast<size_t>(v) * w + u] = 1;
            }
    }
    auto nearest = [](double x) { return static_cast<int>(std::nearbyint(x)); };
    g_pool.parallel_for(h, 2, [&](int first, int last) {
        for (int y = first; y < last; ++y)
            for (int x = 0; x < w; ++x) {
                const auto i = static_cast<size_t>(y) * w + x;
                auto px = src[i];
                if (!revisit.empty() && !revisit[i]) {
                    // For an odd output height both rows of the last expansion
                    // pair share storage. SIMD groups retain the upper row, the
                    // scalar BGR tail retains the lower one.
                    const bool odd_tail = (h % 2 && y == h - 1);
                    const int tail = (3 * w / 8) * 8;
                    auto expand = [&](int py) {
                        auto tap = [](int p, int offset) {
                            return (p & 1) ? (offset < 0 ? 0 : 4) : (offset ? 1 : 6);
                        };
                        int r = 0, g = 0, b = 0;
                        for (int v = -1; v <= 1; ++v) {
                            const int sy = odd_tail && py == y ? mirror(py / 2 + v, ph)
                                                               : std::min(ph - 1, std::abs(py / 2 + v));
                            const auto *row = coarse.data() + static_cast<size_t>(sy) * pw;
                            for (int u = -1; u <= 1; ++u) {
                                const auto at = row[std::min(pw - 1, std::abs(x / 2 + u))];
                                const int weight = tap(x, u) * tap(py, v);
                                r += weight * at.r;
                                g += weight * at.g;
                                b += weight * at.b;
                            }
                        }
                        return PIXEL_RGBA{uint8_t((r + 32) >> 6), uint8_t((g + 32) >> 6), uint8_t((b + 32) >> 6),
                                          px.a};
                    };
                    dst[i] = expand(odd_tail && 3 * x < tail ? y - 1 : y);
                    if (odd_tail && 3 * x < tail && 3 * x + 2 >= tail) {
                        const auto bottom = expand(y);
                        if (3 * x + 1 >= tail)
                            dst[i].g = bottom.g;
                        dst[i].r = bottom.r;
                    }
                    continue;
                }
                int cx = x, cy = y;
                for (int it = 0; it < 5; ++it) {
                    int n = 0, r = 0, g = 0, b = 0, sx = 0, sy = 0;
                    const int left = std::max(0, nearest(cx - radius)),
                              right = std::min(w - 1, nearest(cx + radius));
                    const int top = std::max(0, nearest(cy - radius)),
                              bottom = std::min(h - 1, nearest(cy + radius));
                    for (int j = top; j <= bottom; ++j)
                        for (int k = left; k <= right; ++k) {
                            const auto sample = src[static_cast<size_t>(j) * w + k];
                            if (distance2(px, sample) > limit)
                                continue;
                            r += sample.r;
                            g += sample.g;
                            b += sample.b;
                            sx += k;
                            sy += j;
                            ++n;
                        }
                    if (!n)
                        break;
                    const double inv = 1. / n;
                    const int nx = nearest(sx * inv), ny = nearest(sy * inv);
                    const PIXEL_RGBA next{even_byte(r * inv), even_byte(g * inv), even_byte(b * inv), px.a};
                    const int movement = std::abs(nx - cx) + std::abs(ny - cy);
                    const bool stable = movement == 0 || movement + distance2(px, next) <= 1;
                    px = next;
                    cx = nx;
                    cy = ny;
                    if (stable)
                        break;
                }
                dst[i] = px;
            }
    });
}

// Pyramid initialization, followed by joint spatial/color mean shifts.
void mean_shift(const Image &src, PIXEL_RGBA *dst, int w, int h, int radius, int color, int level) {
    Image parent;
    const int pw = (w + 1) / 2, ph = (h + 1) / 2;
    if (level && w > 1 && h > 1) {
        Image small(static_cast<size_t>(pw) * ph);
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x) {
                int n = 0, r = 0, g = 0, b = 0;
                for (int a = 2 * y; a < std::min(h, 2 * y + 2); ++a)
                    for (int j = 2 * x; j < std::min(w, 2 * x + 2); ++j) {
                        const auto px = src[static_cast<size_t>(a) * w + j];
                        r += px.a * px.r;
                        g += px.a * px.g;
                        b += px.a * px.b;
                        n += px.a;
                    }
                if (n)
                    small[static_cast<size_t>(y) * pw + x] = {rounded(double(r) / n), rounded(double(g) / n),
                                                              rounded(double(b) / n), 255};
            }
        parent.resize(small.size());
        mean_shift(small, parent.data(), pw, ph, (radius + 1) / 2, color, level - 1);
    }
    const int limit = color * color;
    g_pool.parallel_for(h, 2, [&](int from, int to) {
        for (int y = from; y < to; ++y)
            for (int x = 0; x < w; ++x) {
                const auto i = static_cast<size_t>(y) * w + x;
                auto center = src[i];
                if (!center.a) {
                    dst[i] = center;
                    continue;
                }
                if (!parent.empty()) {
                    const auto &init = parent[static_cast<size_t>(y / 2) * pw + x / 2];
                    if (init.a && distance2(center, init) <= limit) {
                        center = init;
                        center.a = src[i].a;
                    }
                }
                int cx = x, cy = y;
                for (int it = 0; it < 5; ++it) {
                    int n = 0, r = 0, g = 0, b = 0, dx = 0, dy = 0;
                    for (int j = std::max(0, cy - radius); j <= std::min(h - 1, cy + radius); ++j)
                        for (int k = std::max(0, cx - radius); k <= std::min(w - 1, cx + radius); ++k) {
                            const auto &px = src[static_cast<size_t>(j) * w + k];
                            if (!px.a || distance2(center, px) > limit)
                                continue;
                            ++n;
                            r += px.r;
                            g += px.g;
                            b += px.b;
                            dx += k - cx;
                            dy += j - cy;
                        }
                    if (!n)
                        break;
                    PIXEL_RGBA next{rounded(double(r) / n), rounded(double(g) / n), rounded(double(b) / n),
                                    center.a};
                    const int sx = static_cast<int>(std::round(double(dx) / n)),
                              sy = static_cast<int>(std::round(double(dy) / n));
                    const bool stable = !sx && !sy && distance2(center, next) <= 1;
                    center = next;
                    cx += sx;
                    cy += sy;
                    if (stable)
                        break;
                }
                dst[i] = center;
            }
    });
}

#pragma float_control(precise, on, push)
void bilateral_legacy(const Image &src, PIXEL_RGBA *dst, int w, int h, int diameter, int range, int space) {
    const int r = std::max(1, diameter ? diameter / 2 : int(std::nearbyint(space * 1.5)));
    struct Tap {
        int x, y;
        float weight;
    };
    std::vector<Tap> taps;
    for (int y = -r; y <= r; ++y)
        for (int x = -r; x <= r; ++x) {
            const int square = x * x + y * y;
            if (square <= r * r)
                taps.push_back({x, y, float(std::exp(-.5 * square / (space * space)))});
        }
    float lut[766];
    for (int i = 0; i <= 765; ++i)
        lut[i] = float(std::exp(-.5 * i * i / (range * range)));
    g_pool.parallel_for(h, 2, [&](int first, int last) {
        for (int y = first; y < last; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                const auto p = src[i];
                float red = 0, green = 0, blue = 0, total = 0;
                for (size_t start = 0; start < taps.size(); start += 4) {
                    float weights[4]{}, rr[4]{}, gg[4]{}, bb[4]{};
                    for (size_t j = 0; j < 4 && start + j < taps.size(); ++j) {
                        const auto &t = taps[start + j];
                        const auto q = src[static_cast<size_t>(mirror(y + t.y, h)) * w + mirror(x + t.x, w)];
                        const float wt =
                            t.weight * lut[std::abs(p.r - q.r) + std::abs(p.g - q.g) + std::abs(p.b - q.b)];
                        weights[j] = wt;
                        rr[j] = wt * q.r;
                        gg[j] = wt * q.g;
                        bb[j] = wt * q.b;
                    }
                    auto sum = [](const float *a) { return (a[0] + a[1]) + (a[2] + a[3]); };
                    red += sum(rr);
                    green += sum(gg);
                    blue += sum(bb);
                    total += sum(weights);
                }
                const float inv = 1.f / total;
                dst[i] = {even_byte(red * inv), even_byte(green * inv), even_byte(blue * inv), p.a};
            }
    });
}
#pragma float_control(pop)

// Legacy color clustering normalizes to the control interval before
// k-means++ and stretches the rounded centroids back to the full byte range.
// Jump to an explicit position in the legacy multiply-with-carry sequence.
// One uniform draw selects the first center; each other center tests three
// double precision draws, consuming six words. Never keep a process-global
// cursor: rendering an earlier frame must not disturb future frames.
constexpr uint64_t kMultiplier = 4164903690u;
constexpr uint64_t kModulus = (kMultiplier << 32) - 1;
uint64_t add_word(uint64_t a, uint64_t b) {
    return a >= kModulus - b ? a - (kModulus - b) : a + b;
}
uint64_t product_mod(uint64_t x, uint64_t y) {
    uint64_t value = 0;
    while (y) {
        if (y & 1)
            value = add_word(value, x);
        y >>= 1;
        x = add_word(x, x);
    }
    return value;
}
uint64_t cluster_state(uint64_t position) {
    uint64_t state = 0xffffffffu;
    uint64_t factor = kMultiplier;
    while (position) {
        if (position & 1)
            state = product_mod(state, factor);
        position >>= 1;
        if (position)
            factor = product_mod(factor, factor);
    }
    return state;
}

#pragma float_control(precise, on, push)
void cluster_legacy(Image &pixels, PIXEL_RGBA *dst, int k, int lo, int hi, uint64_t position) {
    if (hi < lo)
        std::swap(hi, lo);
    const size_t n = pixels.size();
    k = static_cast<int>(std::min(n, static_cast<size_t>(k)));
    auto normalize = [&](int lower, int upper) {
        int lowest = 255, highest = 0;
        for (const auto &p : pixels) {
            lowest = std::min({lowest, int(p.r), int(p.g), int(p.b)});
            highest = std::max({highest, int(p.r), int(p.g), int(p.b)});
        }
        const double scale = highest > lowest ? double(upper - lower) / (highest - lowest) : 0.;
        // The v1 byte converter rounds scale and bias separately to float.
        // Reassociating (value - minimum) * scale moves half-integer ties.
        uint8_t table[256];
        for (int i = 0; i < 256; ++i)
            table[i] = even_byte(float(i) * float(scale) + float(lower - lowest * scale));
        for (auto &p : pixels) {
            p.r = table[p.r];
            p.g = table[p.g];
            p.b = table[p.b];
        }
    };
    normalize(lo, hi);
    uint64_t state = cluster_state(position);
    auto next = [&]() {
        state = uint64_t(uint32_t(state)) * kMultiplier + (state >> 32);
        return uint32_t(state);
    };
    constexpr float step = 1.f / 255.f;
    auto metric = [](PIXEL_RGBA x, PIXEL_RGBA y) {
        const float b = x.b * step - y.b * step, g = x.g * step - y.g * step, r = x.r * step - y.r * step;
        return (b * b + g * g) + r * r;
    };
    std::vector<float> distance(n);
    std::vector<uint8_t> label(n);
    auto seed = pixels[next() % n];
    double total = 0;
    for (size_t i = 0; i < n; ++i) {
        distance[i] = metric(pixels[i], seed);
        total += distance[i];
    }
    for (int center = 1; center < k && total > 0; ++center) {
        double best = std::numeric_limits<double>::infinity();
        for (int trial = 0; trial < 3; ++trial) {
            const uint64_t high = next();
            const double fraction = std::ldexp(double((high << 32) | next()), -64);
            double remaining = total * fraction;
            size_t j = 0;
            while (j + 1 < n && (remaining -= distance[j]) > 0)
                ++j;
            const auto candidate = pixels[j];
            double cost = 0;
            for (size_t i = 0; i < n; ++i)
                cost += std::min(distance[i], metric(pixels[i], candidate));
            if (cost < best) {
                best = double(cost);
                seed = candidate;
            }
        }
        total = best;
        for (size_t i = 0; i < n; ++i) {
            const float d = metric(pixels[i], seed);
            if (d < distance[i]) {
                distance[i] = d;
                label[i] = uint8_t(center);
            }
        }
    }
    struct Accum {
        double r, g, b;
        size_t count;
    };
    Accum sums[32]{};
    for (size_t i = 0; i < n; ++i) {
        auto &s = sums[label[i]];
        const auto p = pixels[i];
        s.r += static_cast<double>(p.r * step);
        s.g += static_cast<double>(p.g * step);
        s.b += static_cast<double>(p.b * step);
        s.count++;
    }
    PIXEL_RGBA palette[32]{};
    for (int j = 0; j < k; ++j) {
        const auto s = sums[j];
        if (s.count) {
            const double inv = 1.0 / static_cast<double>(s.count);
            palette[j] = {even_byte(static_cast<float>(s.r * inv * 255.0)),
                          even_byte(static_cast<float>(s.g * inv * 255.0)),
                          even_byte(static_cast<float>(s.b * inv * 255.0)),
                          255};
        }
    }
    for (size_t i = 0; i < n; ++i) {
        const auto alpha = pixels[i].a;
        pixels[i] = palette[label[i]];
        pixels[i].a = alpha;
    }
    normalize(0, 255);
    std::copy(pixels.begin(), pixels.end(), dst);
}
#pragma float_control(pop)
} // namespace

void mod_classic_filter(SCRIPT_MODULE_PARAM *p) {
    AU2_ABI_BEGIN
    auto *data = static_cast<PIXEL_RGBA *>(p->get_param_data(0));
    const int w = param_int(p, 1, 0), h = param_int(p, 2, 0), op = param_int(p, 3, 0);
    if (!validate_image_ptr_dims(data, w, h) || op < 0 || op > 10) {
        p->set_error("classic_filter: invalid image or operation");
        return;
    }
    const int r = param_int(p, 4, 1);
    Image src(data, data + static_cast<size_t>(w) * h);
    const bool compat = param_bool(p, 10, false);
    if (op == 0) {
        if (compat)
            median_rgb<true>(src, data, w, h, std::clamp(r, 0, 50));
        else
            median_rgb<false>(src, data, w, h, std::clamp(r, 0, 50));
    } else if (op <= 2) {
        const auto fn = compat ? classic_derivative : derivative;
        fn(src, data, w, h, std::clamp(r, 1, 4), op == 2, param_bool(p, 5, false), param_bool(p, 6, true),
           param_bool(p, 7, true), safe_clamp(param_dbl(p, 8, 1.), 0., 10., 1.),
           safe_clamp(param_dbl(p, 9, 0.), -1000., 1000., 0.));
    } else if (op == 3) {
        if (compat)
            shift_pyramid(src, data, w, h, std::clamp(r, 1, 20), std::clamp(param_int(p, 5, 10), 1, 50),
                          std::clamp(param_int(p, 6, 1), 0, 5));
        else
            mean_shift(src, data, w, h, std::clamp(r, 1, 20), std::clamp(param_int(p, 5, 10), 1, 50),
                       std::clamp(param_int(p, 6, 1), 0, 5));
    } else if (op == 4) {
        canny_legacy(src, data, w, h, std::clamp(r, 1, 3), param_bool(p, 5, true), param_int(p, 6, 60),
                     param_int(p, 7, 180));
    } else if (op == 5) {
        blur_legacy(src, data, w, h, std::clamp(r, 1, 300), std::clamp(param_int(p, 5, 10), 1, 300), false, 0, 0,
                    param_int(p, 6, 0) == 0);
    } else if (op == 6) {
        blur_legacy(src, data, w, h, 2 * std::clamp(r, 1, 50) - 1, 2 * std::clamp(param_int(p, 5, 3), 1, 50) - 1,
                    true, safe_clamp(param_dbl(p, 6, 0.), 0., 50., 0.),
                    safe_clamp(param_dbl(p, 7, 0.), 0., 50., 0.), true);
    } else if (op == 7) {
        threshold_legacy(src, data, std::clamp(r, 0, 4), param_bool(p, 5, false),
                         std::clamp(param_int(p, 6, 0), 0, 255));
    } else if (op == 10) {
        bilateral_legacy(src, data, w, h, std::clamp(r, 0, 30), std::clamp(param_int(p, 5, 100), 1, 300),
                         std::clamp(param_int(p, 6, 5), 1, 30));
    } else if (op == 9) {
        cluster_legacy(src, data, std::clamp(r, 1, 32), std::clamp(param_int(p, 5, 0), 0, 255),
                       std::clamp(param_int(p, 6, 255), 0, 255),
                       static_cast<uint64_t>(safe_clamp(param_dbl(p, 7, 0.), 0., 9007199254740991., 0.)));
    } else {
        const int n = 2 * std::clamp(r, 1, 50) + 1;
        blur_legacy(src, data, w, h, n, n, param_int(p, 5, 0) != 0, 0, 0, true, true,
                    std::clamp(param_int(p, 7, 0), 0, 255), param_int(p, 6, 0) != 0);
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}
} // namespace sgfx
