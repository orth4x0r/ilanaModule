// Helpers the parts use to write Faust (compiler/Split.cpp, compiler/ModParts.cpp).
#pragma once

#include "../Catalog.h"
#include "../Patch.h"

#include <cmath>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace ilm::splitgen
{
inline std::string num (double v)
{
    if (! std::isfinite (v)) v = 0.0;
    std::ostringstream os; // the classic locale: "0.5", never "0,5"
    os.imbue (std::locale::classic());
    os.precision (17);
    os << v;
    std::string s = os.str();
    if (s.find_first_of (".eEn") == std::string::npos) s += ".0";
    if (s[0] == '-') s = "(" + s + ")";
    return s;
}

// A cable like `like` (reduce, tools, route) between new ends. If those ends
// are already wired the depths add, so two cables merged into one keep both.
inline void connectLike (Patch& patch, const Cable& like, int from, const std::string& fromPort, int to, const std::string& toPort, float depth)
{
    const Cable probe { from, fromPort, to, toPort };
    for (auto& e : patch.cables)
        if (e.sameEnds (probe)) { e.depth += depth; return; }
    if (! patch.connect (from, fromPort, to, toPort, depth, like.reduce)) return;
    patch.cables.back().tools = like.tools;
    patch.cables.back().via = like.via;
}

inline std::string clampExpr (const std::string& x, double lo, double hi)
{
    return "max(" + num (lo) + ", min(" + num (hi) + ", " + x + "))";
}

// A knob's value <-> its normalised travel (ParamDef::normalise / denormalise).
inline std::string normExpr (const ParamDef& d, const std::string& v)
{
    if (d.max <= d.min) return "0.0";
    const auto c = clampExpr (v, d.min, d.max);
    if (d.logScale && d.min > 0.0f)
        return "(log(" + c + " / " + num (d.min) + ") / " + num (std::log ((double) d.max / d.min)) + ")";
    const auto lin = "((" + c + " - " + num (d.min) + ") / " + num ((double) d.max - d.min) + ")";
    if (d.skew != 1.0f && d.skew > 0.0f) return "pow(" + lin + ", " + num (d.skew) + ")";
    return lin;
}

inline std::string denormExpr (const ParamDef& d, const std::string& n)
{
    const auto c = clampExpr (n, 0.0, 1.0);
    std::string v;
    if (d.logScale && d.min > 0.0f) v = num (d.min) + " * pow(" + num ((double) d.max / d.min) + ", " + c + ")";
    else if (d.skew != 1.0f && d.skew > 0.0f) v = num (d.min) + " + pow(" + c + ", " + num (1.0 / d.skew) + ") * " + num ((double) d.max - d.min);
    else v = num (d.min) + " + " + c + " * " + num ((double) d.max - d.min);
    if (d.kind != ParamKind::Continuous) v = "floor(" + v + " + 0.5)";
    return clampExpr (v, d.min, d.max);
}

// select(index, {a, b, c}): a when index rounds to 0, b at 1, ...; the last for anything past.
inline std::string selectN (const std::string& index, const std::vector<std::string>& options)
{
    std::string e = options.back();
    for (int i = (int) options.size() - 2; i >= 0; --i)
        e = "select2(int(" + index + " + 0.5) == " + std::to_string (i) + ", " + e + ", " + options[(size_t) i] + ")";
    return e;
}

// Signals a cable of this type is inside a block (a Table is none: a slot number).
inline int chans (PortType t) { return t == PortType::Audio ? 2 : t == PortType::Phase ? 3 : 1; }

inline std::string mono (const std::vector<std::string>& ch)
{
    return ch.size() >= 2 ? "(0.5 * (" + ch[0] + " + " + ch[1] + "))" : ch[0];
}

inline ParamDef pknob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {}, bool log = false)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit); p.logScale = log;
    return p;
}

inline ParamDef psteps (std::string id, std::string name, int from, int to, int def)
{
    ParamDef p = pknob (std::move (id), std::move (name), (float) from, (float) to, (float) def);
    p.kind = ParamKind::Choice;
    for (int v = from; v <= to; ++v) p.choices.push_back (std::to_string (v));
    return p;
}

} // namespace ilm::splitgen
