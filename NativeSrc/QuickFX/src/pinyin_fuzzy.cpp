#include "pinyin_fuzzy.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <limits>

namespace qfx {

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty() || s.size() > static_cast<size_t>((std::numeric_limits<int>::max)())) return {};
    const int src_len = static_cast<int>(s.size());
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, s.data(), src_len, nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(
        CP_UTF8, 0, s.data(), src_len, out.data(), needed);
    if (written <= 0) return {};
    out.resize(static_cast<size_t>(written));
    return out;
}

std::string wide_to_utf8(std::wstring_view s) {
    if (s.empty() || s.size() > static_cast<size_t>((std::numeric_limits<int>::max)())) return {};
    const int src_len = static_cast<int>(s.size());
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, s.data(), src_len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    const int written = WideCharToMultiByte(
        CP_UTF8, 0, s.data(), src_len, out.data(), needed, nullptr, nullptr);
    if (written <= 0) return {};
    out.resize(static_cast<size_t>(written));
    return out;
}

std::wstring to_lower_copy(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (ch >= L'A' && ch <= L'Z') {
            out.push_back(static_cast<wchar_t>(ch - L'A' + L'a'));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::wstring trim_ws(std::wstring_view s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r' || s[b] == L'\n')) ++b;
    while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t' || s[e - 1] == L'\r' || s[e - 1] == L'\n')) --e;
    return std::wstring(s.substr(b, e - b));
}

std::string_view trim_sv(std::string_view s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

namespace {

struct PinyinEntry {
    wchar_t ch;
    char    initial;
};

// Explicit Unicode table covering:
// 1. All non-GB2312-Level-1 Hanzi appearing in AviUtl2 / Aul2Box localization
// 2. Polyphonic video-editing Hanzi (e.g. 调->t, 校->j, 重->c, 差->c, 长->c)
// 3. Core VFX / editing vocabulary fallback (works even if CP936 is unavailable)
// Sorted strictly by Unicode codepoint for O(log N) binary search.
constexpr PinyinEntry kExplicitPinyinTable[] = {
    { 0x4E09, 's' }, // 三
    { 0x4E0A, 's' }, // 上
    { 0x4E0B, 'x' }, // 下
    { 0x4E2D, 'z' }, // 中
    { 0x4E3B, 'z' }, // 主
    { 0x4E8C, 'e' }, // 二
    { 0x4E91, 'y' }, // 云
    { 0x4EAE, 'l' }, // 亮
    { 0x4F3D, 'g' }, // 伽 (gamma)
    { 0x4F4D, 'w' }, // 位
    { 0x4F4E, 'd' }, // 低
    { 0x4F53, 't' }, // 体
    { 0x4FDD, 'b' }, // 保
    { 0x4FEE, 'x' }, // 修
    { 0x5012, 'd' }, // 倒
    { 0x5076, 'o' }, // 偶
    { 0x50CF, 'x' }, // 像
    { 0x5149, 'g' }, // 光
    { 0x5168, 'q' }, // 全
    { 0x5171, 'g' }, // 共
    { 0x5185, 'n' }, // 内
    { 0x51B0, 'b' }, // 冰
    { 0x51FA, 'c' }, // 出
    { 0x5206, 'f' }, // 分
    { 0x5207, 'q' }, // 切
    { 0x5220, 's' }, // 删
    { 0x5236, 'z' }, // 制
    { 0x526A, 'j' }, // 剪
    { 0x5272, 'g' }, // 割
    { 0x529B, 'l' }, // 力
    { 0x52A8, 'd' }, // 动
    { 0x534A, 'b' }, // 半
    { 0x5355, 'd' }, // 单
    { 0x5361, 'k' }, // 卡
    { 0x539F, 'y' }, // 原
    { 0x53BB, 'q' }, // 去
    { 0x53C2, 'c' }, // 参
    { 0x53CC, 's' }, // 双
    { 0x53CD, 'f' }, // 反
    { 0x53D1, 'f' }, // 发
    { 0x53D6, 'q' }, // 取
    { 0x53D8, 'b' }, // 变
    { 0x53E0, 'd' }, // 叠
    { 0x5408, 'h' }, // 合
    { 0x540C, 't' }, // 同
    { 0x5411, 'x' }, // 向
    { 0x548C, 'h' }, // 和
    { 0x5494, 'k' }, // 咔
    { 0x54CD, 'x' }, // 响
    { 0x566A, 'z' }, // 噪
    { 0x56DB, 's' }, // 四
    { 0x56FE, 't' }, // 图
    { 0x5706, 'y' }, // 圆
    { 0x573A, 'c' }, // 场
    { 0x5750, 'z' }, // 坐
    { 0x5757, 'k' }, // 块
    { 0x5782, 'c' }, // 垂
    { 0x57DF, 'y' }, // 域
    { 0x57FA, 'j' }, // 基
    { 0x589E, 'z' }, // 增
    { 0x58A8, 'm' }, // 墨
    { 0x590D, 'f' }, // 复
    { 0x591A, 'd' }, // 多
    { 0x5934, 't' }, // 头
    { 0x5947, 'q' }, // 奇
    { 0x5B50, 'z' }, // 子
    { 0x5B57, 'z' }, // 字
    { 0x5B58, 'c' }, // 存
    { 0x5B9A, 'd' }, // 定
    { 0x5B9E, 's' }, // 实
    { 0x5BF9, 'd' }, // 对
    { 0x5BFC, 'd' }, // 导
    { 0x5C04, 's' }, // 射
    { 0x5C16, 'j' }, // 尖
    { 0x5C40, 'j' }, // 局
    { 0x5C42, 'c' }, // 层
    { 0x5C4F, 'p' }, // 屏
    { 0x5C5E, 's' }, // 属
    { 0x5C9A, 'l' }, // 岚
    { 0x5DEE, 'c' }, // 差 (色差)
    { 0x5E03, 'b' }, // 布
    { 0x5E27, 'z' }, // 帧 (GBK non-L1)
    { 0x5E38, 'c' }, // 常
    { 0x5E45, 'f' }, // 幅
    { 0x5E73, 'p' }, // 平
    { 0x5E95, 'd' }, // 底
    { 0x5EA6, 'd' }, // 度
    { 0x5EF6, 'y' }, // 延
    { 0x5F0F, 's' }, // 式
    { 0x5F27, 'h' }, // 弧
    { 0x5F39, 't' }, // 弹
    { 0x5F3A, 'q' }, // 强
    { 0x5F52, 'g' }, // 归
    { 0x5F62, 'x' }, // 形
    { 0x5F69, 'c' }, // 彩
    { 0x5F71, 'y' }, // 影
    { 0x5F84, 'j' }, // 径
    { 0x5FAE, 'w' }, // 微
    { 0x5FC3, 'x' }, // 心
    { 0x5FEB, 'k' }, // 快
    { 0x6210, 'c' }, // 成
    { 0x6247, 's' }, // 扇
    { 0x6269, 'k' }, // 扩
    { 0x626D, 'n' }, // 扭
    { 0x6295, 't' }, // 投
    { 0x6296, 'd' }, // 抖
    { 0x6298, 'z' }, // 折
    { 0x62A0, 'k' }, // 抠
    { 0x62BD, 'c' }, // 抽
    { 0x62CD, 'p' }, // 拍
    { 0x62FC, 'p' }, // 拼
    { 0x6307, 'z' }, // 指
    { 0x6309, 'a' }, // 按
    { 0x632F, 'z' }, // 振
    { 0x6392, 'p' }, // 排
    { 0x63A7, 'k' }, // 控
    { 0x63CF, 'm' }, // 描
    { 0x63D0, 't' }, // 提
    { 0x63D2, 'c' }, // 插
    { 0x63E1, 'w' }, // 握
    { 0x6444, 's' }, // 摄
    { 0x6447, 'y' }, // 摇
    { 0x653E, 'f' }, // 放
    { 0x6548, 'x' }, // 效
    { 0x6563, 's' }, // 散
    { 0x6570, 's' }, // 数
    { 0x6587, 'w' }, // 文
    { 0x6599, 'l' }, // 料
    { 0x659C, 'x' }, // 斜
    { 0x65A9, 'z' }, // 斩
    { 0x65B9, 'f' }, // 方
    { 0x65CB, 'x' }, // 旋
    { 0x65E0, 'w' }, // 无
    { 0x65F6, 's' }, // 时
    { 0x660E, 'm' }, // 明
    { 0x661F, 'x' }, // 星
    { 0x6620, 'y' }, // 映
    { 0x6655, 'y' }, // 晕
    { 0x666F, 'j' }, // 景
    { 0x6676, 'j' }, // 晶
    { 0x66DC, 'y' }, // 曜
    { 0x66DD, 'p' }, // 曝
    { 0x66F2, 'q' }, // 曲
    { 0x66FF, 't' }, // 替
    { 0x6726, 'm' }, // 朦 (GBK non-L1)
    { 0x6728, 'm' }, // 木
    { 0x673A, 'j' }, // 机
    { 0x6750, 'c' }, // 材
    { 0x6781, 'j' }, // 极
    { 0x679C, 'g' }, // 果
    { 0x6805, 's' }, // 栅 (光栅)
    { 0x6807, 'b' }, // 标
    { 0x6821, 'j' }, // 校 (校正)
    { 0x683C, 'g' }, // 格
    { 0x6846, 'k' }, // 框
    { 0x68F1, 'l' }, // 棱
    { 0x6A21, 'm' }, // 模
    { 0x6B63, 'z' }, // 正
    { 0x6B8B, 'c' }, // 残
    { 0x6BDB, 'm' }, // 毛
    { 0x6C14, 'q' }, // 气
    { 0x6C34, 's' }, // 水
    { 0x6C99, 's' }, // 沙
    { 0x6CA1, 'm' }, // 没
    { 0x6CD5, 'f' }, // 法
    { 0x6CE2, 'b' }, // 波
    { 0x6D41, 'l' }, // 流
    { 0x6D6E, 'f' }, // 浮
    { 0x6D88, 'x' }, // 消
    { 0x6DF1, 's' }, // 深
    { 0x6DF7, 'h' }, // 混
    { 0x6E05, 'q' }, // 清
    { 0x6E10, 'j' }, // 渐
    { 0x6E32, 'x' }, // 渲 (GBK non-L1)
    { 0x6E90, 'y' }, // 源
    { 0x6EB6, 'r' }, // 溶
    { 0x6EE4, 'l' }, // 滤
    { 0x6EF4, 'd' }, // 滴
    { 0x6F29, 'x' }, // 漩 (GBK non-L1)
    { 0x6F2A, 'y' }, // 漪
    { 0x706B, 'h' }, // 火
    { 0x7070, 'h' }, // 灰
    { 0x70AB, 'x' }, // 炫
    { 0x70B9, 'd' }, // 点
    { 0x70BD, 'c' }, // 炽
    { 0x70DF, 'y' }, // 烟
    { 0x70E7, 's' }, // 烧
    { 0x70EC, 'j' }, // 烬
    { 0x7130, 'y' }, // 焰
    { 0x7167, 'z' }, // 照
    { 0x71C3, 'r' }, // 燃
    { 0x7247, 'p' }, // 片
    { 0x7269, 'w' }, // 物
    { 0x7384, 'x' }, // 玄
    { 0x7387, 'l' }, // 率
    { 0x739B, 'm' }, // 玛
    { 0x73A9, 'w' }, // 玩
    { 0x73BB, 'b' }, // 玻
    { 0x73C0, 'p' }, // 珀
    { 0x73E0, 'z' }, // 珠
    { 0x7403, 'q' }, // 球
    { 0x7406, 'l' }, // 理
    { 0x7409, 'l' }, // 琉
    { 0x7425, 'h' }, // 琥
    { 0x7480, 'c' }, // 璀
    { 0x7483, 'l' }, // 璃
    { 0x74A8, 'c' }, // 璨
    { 0x7535, 'd' }, // 电
    { 0x753B, 'h' }, // 画
    { 0x7578, 'j' }, // 畸
    { 0x767D, 'b' }, // 白
    { 0x76AE, 'p' }, // 皮
    { 0x76F4, 'z' }, // 直
    { 0x77E2, 's' }, // 矢
    { 0x77E9, 'j' }, // 矩
    { 0x7802, 's' }, // 砂
    { 0x7834, 'p' }, // 破
    { 0x788E, 's' }, // 碎
    { 0x78E8, 'm' }, // 磨
    { 0x793A, 's' }, // 示
    { 0x79BB, 'l' }, // 离
    { 0x7A0B, 'c' }, // 程
    { 0x7A33, 'w' }, // 稳
    { 0x7A79, 'q' }, // 穹
    { 0x7A7A, 'k' }, // 空
    { 0x7ACB, 'l' }, // 立
    { 0x7B26, 'f' }, // 符
    { 0x7B94, 'b' }, // 箔
    { 0x7BAD, 'j' }, // 箭
    { 0x7C27, 'h' }, // 簧
    { 0x7C7B, 'l' }, // 类
    { 0x7C92, 'l' }, // 粒
    { 0x7CCA, 'h' }, // 糊
    { 0x7D20, 's' }, // 素
    { 0x7D27, 'j' }, // 紧
    { 0x7EB8, 'z' }, // 纸
    { 0x7EB9, 'w' }, // 纹
    { 0x7EBF, 'x' }, // 线
    { 0x7EC4, 'z' }, // 组
    { 0x7EC6, 'x' }, // 细
    { 0x7ED8, 'h' }, // 绘
    { 0x7ED9, 'g' }, // 给
    { 0x7EE3, 'x' }, // 绣
    { 0x7EF4, 'w' }, // 维
    { 0x7F13, 'h' }, // 缓
    { 0x7F16, 'b' }, // 编
    { 0x7F18, 'y' }, // 缘
    { 0x7F24, 'b' }, // 缤
    { 0x7F29, 's' }, // 缩
    { 0x7F51, 'w' }, // 网
    { 0x7F69, 'z' }, // 罩
    { 0x7FE0, 'c' }, // 翠
    { 0x7FE1, 'f' }, // 翡
    { 0x8000, 'y' }, // 耀
    { 0x8026, 'o' }, // 耦
    { 0x8054, 'l' }, // 联
    { 0x805A, 'j' }, // 聚
    { 0x80E7, 'l' }, // 胧 (GBK non-L1)
    { 0x81EA, 'z' }, // 自
    { 0x8272, 's' }, // 色
    { 0x8282, 'j' }, // 节
    { 0x8292, 'm' }, // 芒
    { 0x865A, 'x' }, // 虚
    { 0x87BA, 'l' }, // 螺
    { 0x884C, 'x' }, // 行
    { 0x8861, 'h' }, // 衡
    { 0x8865, 'b' }, // 补
    { 0x8868, 'b' }, // 表
    { 0x88C1, 'c' }, // 裁
    { 0x8936, 'z' }, // 褶
    { 0x89C6, 's' }, // 视
    { 0x89D2, 'j' }, // 角
    { 0x89E3, 'j' }, // 解
    { 0x8BBE, 's' }, // 设
    { 0x8C03, 't' }, // 调 (调色/色调)
    { 0x8D1D, 'b' }, // 贝
    { 0x8D28, 'z' }, // 质
    { 0x8D34, 't' }, // 贴
    { 0x8D85, 'c' }, // 超
    { 0x8DDD, 'j' }, // 距
    { 0x8DDF, 'g' }, // 跟
    { 0x8E2A, 'z' }, // 踪
    { 0x8F68, 'g' }, // 轨
    { 0x8F6C, 'z' }, // 转
    { 0x8F89, 'h' }, // 辉
    { 0x8FB9, 'b' }, // 边
    { 0x8FDF, 'c' }, // 迟
    { 0x8FE9, 'd' }, // 迭
    { 0x8FFD, 'z' }, // 追
    { 0x9000, 't' }, // 退
    { 0x900F, 't' }, // 透
    { 0x901F, 's' }, // 速
    { 0x9053, 'd' }, // 道
    { 0x906E, 'z' }, // 遮
    { 0x91CD, 'c' }, // 重
    { 0x91CF, 'l' }, // 量
    { 0x91D1, 'j' }, // 金
    { 0x949B, 't' }, // 钛
    { 0x949F, 'z' }, // 钟
    { 0x94C1, 't' }, // 铁
    { 0x9510, 'r' }, // 锐
    { 0x951A, 'm' }, // 锚
    { 0x9542, 'l' }, // 镂
    { 0x955C, 'j' }, // 镜
    { 0x957F, 'c' }, // 长
    { 0x95EA, 's' }, // 闪
    { 0x95F4, 'j' }, // 间
    { 0x9608, 'y' }, // 阈 (GBK non-L1)
    { 0x9634, 'y' }, // 阴
    { 0x9635, 'z' }, // 阵
    { 0x964D, 'j' }, // 降
    { 0x968F, 's' }, // 随
    { 0x96F7, 'l' }, // 雷
    { 0x96FE, 'w' }, // 雾
    { 0x9706, 't' }, // 霆
    { 0x9713, 'n' }, // 霓
    { 0x9739, 'l' }, // 雳
    { 0x973E, 'm' }, // 霾
    { 0x9744, 'a' }, // 霭
    { 0x9762, 'm' }, // 面
    { 0x97F3, 'y' }, // 音
    { 0x9884, 'y' }, // 预
    { 0x9891, 'p' }, // 频
    { 0x989C, 'y' }, // 颜
    { 0x98CE, 'f' }, // 风
    { 0x9A6C, 'm' }, // 马
    { 0x9A71, 'q' }, // 驱
    { 0x9AA8, 'g' }, // 骨
    { 0x9ABC, 'g' }, // 骼 (GBK non-L1)
    { 0x9AD8, 'g' }, // 高
    { 0x9B54, 'm' }, // 魔
};

consteval bool verify_explicit_pinyin_sorted() {
    constexpr size_t n = sizeof(kExplicitPinyinTable) / sizeof(kExplicitPinyinTable[0]);
    for (size_t i = 1; i < n; ++i) {
        if (kExplicitPinyinTable[i - 1].ch >= kExplicitPinyinTable[i].ch) {
            return false;
        }
    }
    return true;
}
static_assert(verify_explicit_pinyin_sorted(), "kExplicitPinyinTable must be strictly sorted and unique");

// Standard GB2312 Level-1 (3,755 characters) Pinyin initial lower boundaries
struct GbBoundary {
    uint16_t start_code;
    char     initial;
};

constexpr GbBoundary kGb2312Boundaries[] = {
    { 0xB0A1, 'a' },
    { 0xB0C5, 'b' },
    { 0xB2C1, 'c' },
    { 0xB4EE, 'd' },
    { 0xB6EA, 'e' },
    { 0xB7A2, 'f' },
    { 0xB8C1, 'g' },
    { 0xB9FE, 'h' },
    { 0xBBF7, 'j' },
    { 0xBFA6, 'k' },
    { 0xC0AC, 'l' },
    { 0xC2E8, 'm' },
    { 0xC4C3, 'n' },
    { 0xC5B6, 'o' },
    { 0xC5BE, 'p' },
    { 0xC6DA, 'q' },
    { 0xC8BB, 'r' },
    { 0xC8F6, 's' },
    { 0xCBFA, 't' },
    { 0xCDDA, 'w' },
    { 0xCEF4, 'x' },
    { 0xD1B9, 'y' },
    { 0xD4D1, 'z' },
};

bool is_word_boundary_char(wchar_t c) noexcept {
    return c == L' ' || c == L'\\' || c == L'/' || c == L'_' || c == L'-' ||
           c == L'@' || c == L'(' || c == L')' || c == L'[' || c == L']' || c == L'.';
}

bool is_ascii_query(std::wstring_view q) noexcept {
    for (wchar_t c : q) {
        if (c > 0x7F) return false;
    }
    return !q.empty();
}

int score_text_field(std::wstring_view field, std::wstring_view token, int base_mult) noexcept {
    if (field.empty() || token.empty()) return 0;

    // 1. Exact match
    if (field == token) {
        return (1000 * base_mult) / 100;
    }

    // 2. Prefix match
    if (field.size() >= token.size() && field.compare(0, token.size(), token) == 0) {
        const int tightness = static_cast<int>(token.size() * 40 / field.size());
        return ((720 + tightness) * base_mult) / 100;
    }

    // 3. Substring match (with word-boundary bonus)
    const size_t pos = field.find(token);
    if (pos != std::wstring_view::npos) {
        const bool boundary = (pos == 0) || is_word_boundary_char(field[pos - 1]);
        const int raw = boundary ? 480 : 320;
        const int early_bonus = (pos < 16) ? static_cast<int>((16 - pos) * 2) : 0;
        return ((raw + early_bonus) * base_mult) / 100;
    }

    // 4. Ordered subsequence match
    size_t qi = 0;
    int consecutive = 0;
    int best_consecutive = 0;
    int boundary_hits = 0;
    for (size_t fi = 0; fi < field.size() && qi < token.size(); ++fi) {
        if (field[fi] == token[qi]) {
            if (fi == 0 || is_word_boundary_char(field[fi - 1])) ++boundary_hits;
            ++consecutive;
            if (consecutive > best_consecutive) best_consecutive = consecutive;
            ++qi;
        } else {
            consecutive = 0;
        }
    }
    if (qi == token.size()) {
        const int raw = 110 + best_consecutive * 18 + boundary_hits * 14;
        return (raw * base_mult) / 100;
    }
    return 0;
}

int score_pinyin_field(std::string_view py, std::string_view token, int base_mult) noexcept {
    if (py.empty() || token.empty()) return 0;

    if (py == token) {
        return (680 * base_mult) / 100;
    }
    if (py.size() >= token.size() && py.compare(0, token.size(), token) == 0) {
        const int tightness = static_cast<int>(token.size() * 45 / py.size());
        return ((560 + tightness) * base_mult) / 100;
    }
    const size_t pos = py.find(token);
    if (pos != std::string_view::npos) {
        const int early_bonus = (pos < 10) ? static_cast<int>((10 - pos) * 3) : 0;
        return ((400 + early_bonus) * base_mult) / 100;
    }

    // Subsequence on Pinyin initials
    size_t qi = 0;
    int consecutive = 0;
    int best_consecutive = 0;
    for (size_t fi = 0; fi < py.size() && qi < token.size(); ++fi) {
        if (py[fi] == token[qi]) {
            ++consecutive;
            if (consecutive > best_consecutive) best_consecutive = consecutive;
            ++qi;
        } else {
            consecutive = 0;
        }
    }
    if (qi == token.size()) {
        return ((150 + best_consecutive * 20) * base_mult) / 100;
    }
    return 0;
}

bool item_matches_filter(const CatalogItem& item, FilterMode mode) noexcept {
    switch (mode) {
        case FilterMode::All:     return true;
        case FilterMode::Effects: return item.kind == ItemKind::FilterEffect || item.kind == ItemKind::NativePlugin;
        case FilterMode::Objects: return item.kind == ItemKind::CustomObject || item.is_input_object;
        case FilterMode::Presets: return item.kind == ItemKind::PresetObject;
        case FilterMode::Plugins: return item.kind == ItemKind::NativePlugin;
        case FilterMode::Camera:  return item.kind == ItemKind::Camera || item.kind == ItemKind::Scene;
    }
    return true;
}

} // namespace

char hanzi_to_pinyin_initial(wchar_t ch) noexcept {
    if (ch < 0x4E00 || ch > 0x9FFF) return '\0';

    // 1. Check explicit override / non-L1 table first (sorted binary search)
    constexpr size_t kTableSize = sizeof(kExplicitPinyinTable) / sizeof(kExplicitPinyinTable[0]);
    size_t lo = 0;
    size_t hi = kTableSize;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (kExplicitPinyinTable[mid].ch == ch) {
            return kExplicitPinyinTable[mid].initial;
        }
        if (kExplicitPinyinTable[mid].ch < ch) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    // 2. GB2312 Level-1 range lookup via CP936 (covers all 3,755 common Simplified Hanzi)
    char mb[4] = {};
    BOOL used_default = FALSE;
    const int n = WideCharToMultiByte(936, 0, &ch, 1, mb, 4, nullptr, &used_default);
    if (n == 2 && !used_default) {
        const uint8_t hi_b = static_cast<uint8_t>(mb[0]);
        const uint8_t lo_b = static_cast<uint8_t>(mb[1]);
        const uint16_t code = static_cast<uint16_t>((static_cast<uint16_t>(hi_b) << 8) | lo_b);
        if (code >= 0xB0A1 && code <= 0xD7F9) {
            constexpr size_t kBoundCount = sizeof(kGb2312Boundaries) / sizeof(kGb2312Boundaries[0]);
            for (size_t i = kBoundCount; i-- > 0;) {
                if (code >= kGb2312Boundaries[i].start_code) {
                    return kGb2312Boundaries[i].initial;
                }
            }
        }
    }
    return '\0';
}

std::string build_pinyin_initials(std::wstring_view text) {
    std::string out;
    out.reserve(text.size());
    for (wchar_t ch : text) {
        if (ch >= L'A' && ch <= L'Z') {
            out.push_back(static_cast<char>(ch - L'A' + L'a'));
        } else if ((ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9')) {
            out.push_back(static_cast<char>(ch));
        } else if (ch >= 0x4E00 && ch <= 0x9FFF) {
            const char p = hanzi_to_pinyin_initial(ch);
            if (p != '\0') out.push_back(p);
        }
    }
    return out;
}

void prepare_search_keys(CatalogItem& item) {
    if (item.display_zh.empty()) {
        item.display_zh = item.effect_name;
    }
    item.key_zh_lower  = to_lower_copy(item.display_zh);
    item.key_en_lower  = to_lower_copy(item.display_en);
    item.key_eff_lower = to_lower_copy(item.effect_name);
    item.key_cat_lower = to_lower_copy(item.category);
    item.pinyin_zh     = build_pinyin_initials(item.display_zh);
    item.pinyin_cat    = build_pinyin_initials(item.category);
}

QuerySpec parse_query_prefix(std::wstring_view raw_query, FilterMode ui_chip_mode) {
    QuerySpec spec;
    spec.mode = ui_chip_mode;
    std::wstring trimmed = trim_ws(raw_query);
    if (!trimmed.empty()) {
        const wchar_t first = trimmed[0];
        if (first == L'@') {
            spec.mode = FilterMode::Objects;
            trimmed = trim_ws(std::wstring_view(trimmed).substr(1));
        } else if (first == L'#') {
            spec.mode = FilterMode::Presets;
            trimmed = trim_ws(std::wstring_view(trimmed).substr(1));
        } else if (first == L'!') {
            spec.mode = FilterMode::Plugins;
            trimmed = trim_ws(std::wstring_view(trimmed).substr(1));
        } else if (first == L'$') {
            spec.mode = FilterMode::Camera;
            trimmed = trim_ws(std::wstring_view(trimmed).substr(1));
        }
    }
    spec.clean_query = to_lower_copy(trimmed);
    return spec;
}

std::vector<RankedResult> rank_catalog(
    const std::vector<CatalogItem>& items,
    std::wstring_view raw_query,
    FilterMode ui_chip_mode,
    const std::unordered_map<std::wstring, uint32_t>& mru_ranks,
    size_t max_results)
{
    if (max_results == 0 || items.empty()) return {};
    const QuerySpec spec = parse_query_prefix(raw_query, ui_chip_mode);

    // Split clean_query into whitespace-separated tokens (ASCII space/tab + CJK ideographic space)
    auto is_tok_sep = [](wchar_t ch) noexcept {
        return ch == L' ' || ch == L'\t' || ch == L'\u3000';
    };
    std::vector<std::wstring> tokens;
    {
        size_t i = 0;
        while (i < spec.clean_query.size()) {
            while (i < spec.clean_query.size() && is_tok_sep(spec.clean_query[i])) ++i;
            const size_t start = i;
            while (i < spec.clean_query.size() && !is_tok_sep(spec.clean_query[i])) ++i;
            if (i > start) {
                tokens.emplace_back(spec.clean_query.substr(start, i - start));
            }
        }
    }

    // Precompute ASCII tokens for Pinyin matching
    std::vector<std::string> ascii_tokens;
    ascii_tokens.reserve(tokens.size());
    for (const auto& t : tokens) {
        if (is_ascii_query(t)) {
            ascii_tokens.push_back(wide_to_utf8(t));
        } else {
            ascii_tokens.emplace_back();
        }
    }

    const size_t cap = std::min(items.size(), max_results);
    std::vector<RankedResult> results;
    results.reserve(cap);

    for (size_t idx = 0; idx < items.size(); ++idx) {
        const CatalogItem& item = items[idx];
        if (!item_matches_filter(item, spec.mode)) continue;

        int mru_bonus = 0;
        if (!mru_ranks.empty()) {
            const auto it = mru_ranks.find(item.effect_name);
            if (it != mru_ranks.end()) {
                // Higher rank number = more recently used
                mru_bonus = 120 + static_cast<int>(std::min<uint32_t>(it->second, 130));
            }
        }

        if (tokens.empty()) {
            // Default ordering when search box is empty:
            // MRU first, then FilterEffect -> CustomObject/Camera/Scene -> PresetObject -> NativePlugin LAST
            const int base = mru_bonus + default_kind_rank_score(item.kind);
            results.push_back({ idx, base });
            continue;
        }

        int total_score = 0;
        bool all_matched = true;
        for (size_t ti = 0; ti < tokens.size(); ++ti) {
            const std::wstring& tok = tokens[ti];
            int best = 0;
            best = std::max(best, score_text_field(item.key_zh_lower,  tok, 100));
            best = std::max(best, score_text_field(item.key_en_lower,  tok, 92));
            best = std::max(best, score_text_field(item.key_eff_lower, tok, 88));
            best = std::max(best, score_text_field(item.key_cat_lower, tok, 45));

            if (!ascii_tokens[ti].empty()) {
                best = std::max(best, score_pinyin_field(item.pinyin_zh,  ascii_tokens[ti], 100));
                best = std::max(best, score_pinyin_field(item.pinyin_cat, ascii_tokens[ti], 42));
            }

            if (best <= 0) {
                all_matched = false;
                break;
            }
            total_score += best;
        }

        if (all_matched) {
            // Gentle tie-break priority: FilterEffect over NativePlugin unless user explicitly prefixed '!'
            int kind_tiebreak = 0;
            if (spec.mode != FilterMode::Plugins) {
                if (item.kind == ItemKind::FilterEffect) {
                    kind_tiebreak = 14;
                } else if (item.kind == ItemKind::CustomObject ||
                           item.kind == ItemKind::Camera ||
                           item.kind == ItemKind::Scene) {
                    kind_tiebreak = 8;
                } else if (item.kind == ItemKind::PresetObject) {
                    kind_tiebreak = 6;
                } else {
                    kind_tiebreak = 0;
                }
            }
            // Slight boost for shorter display names on tie, plus MRU boost
            const int brevity = (item.display_zh.size() < 24)
                ? static_cast<int>(24 - item.display_zh.size()) : 0;
            results.push_back({ idx, total_score + kind_tiebreak + brevity + mru_bonus });
        }
    }

    auto cmp = [&](const RankedResult& a, const RankedResult& b) {
        if (a.score != b.score) return a.score > b.score;
        const auto& ia = items[a.item_index];
        const auto& ib = items[b.item_index];
        if (ia.display_zh != ib.display_zh) return ia.display_zh < ib.display_zh;
        return ia.effect_name < ib.effect_name;
    };

    if (results.size() > cap) {
        std::partial_sort(results.begin(), results.begin() + static_cast<std::ptrdiff_t>(cap), results.end(), cmp);
        results.resize(cap);
    } else {
        std::sort(results.begin(), results.end(), cmp);
    }
    return results;
}

namespace {

std::wstring strip_aul2box_prefix(std::wstring_view cat) {
    constexpr std::wstring_view kPrefix = L"Aul2Box\\";
    if (cat.size() > kPrefix.size() && cat.compare(0, kPrefix.size(), kPrefix) == 0) {
        return std::wstring(cat.substr(kPrefix.size()));
    }
    return std::wstring(cat);
}

bool ends_with_w(std::wstring_view s, std::wstring_view suffix) noexcept {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool starts_with_w(std::wstring_view s, std::wstring_view prefix) noexcept {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

// Match original IDs, so changing the display language cannot reshuffle folders.
struct MenuRank {
    int folder = 50;
    size_t item = SIZE_MAX;
};

MenuRank menu_rank(std::wstring_view id) {
    static const auto ranks = [] {
        std::unordered_map<std::wstring_view, MenuRank> result;
        int folder = 0;
#define AUL2_GROUP(pool, priority, label) folder = priority;
#define AUL2_ITEM(name) result.emplace(name, MenuRank{folder, result.size()});
#define AUL2_MOVED(name, previous) AUL2_ITEM(name)
#include "menu_order.inc"
#undef AUL2_MOVED
#undef AUL2_ITEM
#undef AUL2_GROUP
        return result;
    }();
    const auto it = ranks.find(id);
    return it == ranks.end() ? MenuRank{} : it->second;
}

} // namespace

FolderGroupSpec classify_item_folder(const CatalogItem& item) {
    FolderGroupSpec spec;
    spec.kind = item.kind;

    // Tier 3 (VERY BOTTOM): NativePlugin — collapsed by default!
    if (item.kind == ItemKind::NativePlugin) {
        spec.key              = L"F:PLUGIN";
        spec.title            = L"\u539F\u751F\u63D2\u4EF6"; // 原生插件
        spec.tier             = 3;
        spec.sub_order        = 0;
        spec.default_expanded = false;
        return spec;
    }

    // Tier 2: PresetObject (.object presets)
    if (item.kind == ItemKind::PresetObject) {
        spec.key              = L"F:PRESET";
        spec.title            = L"\u5E38\u7528\u9884\u8BBE (.object)"; // 常用预设 (.object)
        spec.tier             = 2;
        spec.sub_order        = 0;
        spec.default_expanded = true;
        return spec;
    }

    // Tier 1: CustomObject / Camera / Scene
    if (item.kind == ItemKind::Camera) {
        spec.key              = L"F:CAMERA";
        spec.title            = L"\u6444\u50CF\u673A"; // 摄像机
        spec.tier             = 1;
        spec.sub_order        = 80;
        spec.default_expanded = false;
        return spec;
    }
    if (item.kind == ItemKind::Scene) {
        spec.key              = L"F:SCENE";
        spec.title            = L"\u8F6C\u573A\u6548\u679C"; // 转场效果
        spec.tier             = 1;
        spec.sub_order        = 90;
        spec.default_expanded = false;
        return spec;
    }
    if (item.kind == ItemKind::CustomObject) {
        spec.tier             = 1;
        spec.default_expanded = false;
        if (starts_with_w(item.category, L"\u5185\u7F6E\\")) { // built-in prefix
            spec.key       = L"F:OBJ:BUILTIN";
            spec.title     = L"\u5185\u7F6E\u7269\u4EF6\u4E0E\u63A7\u5236"; // 内置物件与控制
            spec.sub_order = 10;
            return spec;
        }
        std::wstring clean = strip_aul2box_prefix(item.category);
        if (clean.empty()) {
            if (ends_with_w(item.effect_name, L"@ExEdit_Plus")) {
                spec.key       = L"F:OBJ:EXEDIT";
                spec.title     = L"ExEdit_Plus \u7269\u4EF6"; // ExEdit_Plus 物件
                spec.sub_order = 70;
            } else {
                spec.key       = L"F:OBJ:CUSTOM";
                spec.title     = L"\u81EA\u5B9A\u4E49\u7269\u4EF6"; // 自定义物件
                spec.sub_order = 60;
            }
            return spec;
        }
        if (clean == L"\u5B9A\u756A\u52B9\u679C") { // 定番効果
            clean = L"\u7ECF\u5178\u7269\u4EF6"; // 经典物件
        }
        spec.key       = L"F:OBJ:" + clean;
        spec.title     = std::move(clean);
        const auto rank = menu_rank(item.effect_name);
        spec.sub_order = rank.item == SIZE_MAX ? 30 : rank.folder;
        return spec;
    }

    // Tier 0 (FIRST): FilterEffect
    spec.tier             = 0;
    spec.default_expanded = false;

    if (starts_with_w(item.category, L"\u5185\u7F6E\\")) { // built-in prefix
        spec.key       = L"F:FX:BUILTIN";
        spec.title     = L"\u5185\u7F6E\u6548\u679C"; // 内置效果
        spec.sub_order = 95;
        return spec;
    }

    std::wstring clean = strip_aul2box_prefix(item.category);
    if (clean == L"\u5B9A\u756A\u52B9\u679C") { // 定番効果
        clean = L"\u7ECF\u5178\u5E38\u7528\u6548\u679C"; // 经典常用效果
    }
    if (clean.empty()) {
        if (ends_with_w(item.effect_name, L"@ExEdit_Plus")) {
            spec.key       = L"F:FX:EXEDIT";
            spec.title     = L"ExEdit_Plus \u6548\u679C"; // ExEdit_Plus 效果
            spec.sub_order = 90;
        } else {
            spec.key       = L"F:FX:OTHER";
            spec.title     = L"\u5176\u4ED6\u6548\u679C"; // 其他效果
            spec.sub_order = 98;
        }
        return spec;
    }

    spec.key       = L"F:FX:" + clean;
    spec.title     = clean;
    spec.sub_order = menu_rank(item.effect_name).folder;
    spec.default_expanded = spec.sub_order <= 4;
    return spec;
}

std::vector<DisplayRow> build_folder_display_rows(
    const std::vector<CatalogItem>& items,
    FilterMode mode,
    const std::unordered_map<std::wstring, bool>& expand_overrides,
    const std::unordered_map<std::wstring, uint32_t>& mru_ranks,
    size_t* out_total_items)
{
    struct FolderBucket {
        FolderGroupSpec     spec;
        std::vector<size_t> item_indices;
    };

    std::vector<FolderBucket> buckets;
    std::unordered_map<std::wstring, size_t> bucket_index_by_key;
    size_t total_items = 0;
    std::vector<size_t> item_order(items.size(), SIZE_MAX);

    for (size_t idx = 0; idx < items.size(); ++idx) {
        const CatalogItem& item = items[idx];
        if (!item_matches_filter(item, mode)) continue;
        ++total_items;

        FolderGroupSpec spec = classify_item_folder(item);
        if (item.kind != ItemKind::PresetObject) {
            item_order[idx] = menu_rank(item.effect_name).item;
        }
        auto it = bucket_index_by_key.find(spec.key);
        if (it == bucket_index_by_key.end()) {
            bucket_index_by_key[spec.key] = buckets.size();
            FolderBucket b;
            b.spec = std::move(spec);
            b.item_indices.push_back(idx);
            buckets.push_back(std::move(b));
        } else {
            auto& bucket = buckets[it->second];
            // A hidden legacy script may have been scanned before a public entry.
            if (spec.sub_order < bucket.spec.sub_order) bucket.spec = std::move(spec);
            bucket.item_indices.push_back(idx);
        }
    }

    if (out_total_items) *out_total_items = total_items;

    // Sort buckets by (tier, sub_order, title) so FilterEffect is FIRST and NativePlugin is LAST
    std::sort(buckets.begin(), buckets.end(), [](const FolderBucket& a, const FolderBucket& b) {
        if (a.spec.tier != b.spec.tier) return a.spec.tier < b.spec.tier;
        if (a.spec.sub_order != b.spec.sub_order) return a.spec.sub_order < b.spec.sub_order;
        return a.spec.title < b.spec.title;
    });

    // Keep the curated list stable. Unlisted entries retain MRU and name ordering.
    for (auto& b : buckets) {
        std::sort(b.item_indices.begin(), b.item_indices.end(), [&](size_t ia, size_t ib) {
            if (item_order[ia] != item_order[ib]) return item_order[ia] < item_order[ib];
            uint32_t ma = 0;
            uint32_t mb = 0;
            if (!mru_ranks.empty()) {
                if (auto it = mru_ranks.find(items[ia].effect_name); it != mru_ranks.end()) ma = it->second;
                if (auto it = mru_ranks.find(items[ib].effect_name); it != mru_ranks.end()) mb = it->second;
            }
            if (ma != mb) return ma > mb;
            if (items[ia].display_zh != items[ib].display_zh) {
                return items[ia].display_zh < items[ib].display_zh;
            }
            return items[ia].effect_name < items[ib].effect_name;
        });
    }

    const bool single_bucket = (buckets.size() == 1);

    std::vector<DisplayRow> rows;
    rows.reserve(buckets.size() + total_items);

    for (const auto& b : buckets) {
        bool expanded = b.spec.default_expanded;
        // When user explicitly filters to a dedicated tab (e.g. !插件, @物件, #预设, $摄像),
        // auto-expand its matching folders unless the user manually toggled them.
        if (single_bucket || (mode == FilterMode::Camera && b.spec.tier == 1)) {
            expanded = true;
        } else if (mode == FilterMode::Objects && b.spec.tier == 1) {
            expanded = (b.spec.sub_order <= 30);
        }

        if (auto oit = expand_overrides.find(b.spec.key); oit != expand_overrides.end()) {
            expanded = oit->second;
        }

        DisplayRow hdr;
        hdr.is_folder    = true;
        hdr.folder_key   = b.spec.key;
        hdr.folder_title = b.spec.title;
        hdr.folder_count = b.item_indices.size();
        hdr.expanded     = expanded;
        hdr.folder_kind  = b.spec.kind;
        rows.push_back(std::move(hdr));

        if (expanded) {
            for (size_t item_idx : b.item_indices) {
                DisplayRow child;
                child.is_folder   = false;
                child.item_index  = item_idx;
                child.folder_key  = b.spec.key;
                child.folder_kind = b.spec.kind;
                rows.push_back(std::move(child));
            }
        }
    }

    return rows;
}

} // namespace qfx
