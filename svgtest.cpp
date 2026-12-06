// Tests for usvg: SVG parsing, CSS styling, bounds, dirty rects, serialization, and rendering
// usvg supports a useful subset of SVG (and CSS) covering most common documents, not the full spec - tests
//  check the supported subset, and that unsupported features (clip-path, mask, filter, markers, etc.) don't
//  break supported content and are preserved when saving.
// Unit checks use small documents in this file; render tests render each <name>.svg in <test folder>/usvg/ and
//  compare to <name>_ref.png (fuzzy compare, see imagecompare.h), then save the document, reload it and check
//  that it renders the same and that saving again gives the same text.  Output (renders, diffs, saved SVG) goes
//  to <out folder>/usvg/

#include "scribbletest.h"
#include "usvg/svgparser.h"
#include "usvg/svgwriter.h"
#include "usvg/svgpainter.h"
#include "ulib/fileutil.h"
#include "ulib/stringutil.h"
#include <sstream>
#include <chrono>

namespace {

std::string serialize(SvgNode* node)
{
  XmlStreamWriter xw;
  SvgWriter(xw).serialize(node);
  std::ostringstream ss;
  xw.save(ss);
  return ss.str();
}

SvgDocument* parseSvg(const std::string& s) { return SvgParser().parseString(s.c_str(), s.size()); }

// render w/ SW renderer onto white background
Image renderSvg(const SvgDocument* doc, int w, int h)
{
  Image img(w, h);
  Painter painter(Painter::PAINT_SW, &img);
  painter.beginFrame();
  painter.fillRect(painter.deviceRect, Color::WHITE);
  SvgPainter(&painter).drawNode(doc);
  painter.endFrame();
  return img;
}

Color pixel(const Image& img, int x, int y)
{
  const unsigned char* p = img.constBytes() + 4*(y*img.width + x);
  return Color(p[0], p[1], p[2], p[3]);
}

bool near(Color a, Color b, int tol = 8)
{
  return std::abs(a.red() - b.red()) <= tol && std::abs(a.green() - b.green()) <= tol
      && std::abs(a.blue() - b.blue()) <= tol && std::abs(a.alpha() - b.alpha()) <= tol;
}

bool near(real a, real b, real tol = 1E-3) { return std::abs(a - b) <= tol; }
bool near(Point a, Point b, real tol = 1E-3) { return near(a.x, b.x, tol) && near(a.y, b.y, tol); }
bool near(const Rect& a, const Rect& b, real tol = 1E-3)
{
  return near(a.left, b.left, tol) && near(a.top, b.top, tol)
      && near(a.right, b.right, tol) && near(a.bottom, b.bottom, tol);
}

std::string str(Color c) { return fstring("rgba(%d,%d,%d,%d)", c.red(), c.green(), c.blue(), c.alpha()); }
std::string str(Point p) { return fstring("(%g,%g)", p.x, p.y); }
std::string str(const Rect& r) { return fstring("[%g,%g - %g,%g]", r.left, r.top, r.right, r.bottom); }

// path as string of points, each prefixed w/ its command, e.g. "M0,0 L10,0 Q15,5 Q20,0"; curves are stored as
//  control point(s) and end point all w/ the curve command; closepath is a LineTo to start of subpath
std::string pathStr(const Path2D& path)
{
  std::string s;
  for(int ii = 0; ii < path.size(); ++ii) {
    Path2D::PathCommand cmd = path.command(ii);
    const char* c = cmd == Path2D::MoveTo ? "M" : cmd == Path2D::LineTo ? "L" : cmd == Path2D::QuadTo ? "Q" : "C";
    s += fstring("%s%s%g,%g", ii ? " " : "", c, path.point(ii).x, path.point(ii).y);
  }
  return s;
}

void writeFile(const std::string& filename, const std::string& data)
{
  FileStream f(filename.c_str(), "wb");
  f.write(data.data(), data.size());
  f.close();
}

// find node by id, including inside nested <svg> (named nodes are registered on the nearest SvgDocument)
SvgNode* findId(SvgNode* node, const char* id)
{
  if(!node) return NULL;
  if(strcmp(node->xmlId(), id) == 0) return node;
  if(SvgContainerNode* c = node->asContainerNode()) {
    for(SvgNode* child : c->children()) {
      if(SvgNode* res = findId(child, id)) return res;
    }
  }
  return NULL;
}

const char* svgHead = "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\""
    " width=\"200\" height=\"200\">";

std::string svgDoc(const std::string& body) { return svgHead + body + "</svg>"; }

}  // namespace

void ScribbleTest::runUsvgTests(const std::string& testPath, bool updateRefs)
{
  auto t0 = std::chrono::steady_clock::now();
  createPath(outPath + "/usvg");
  nFailed = 0;
  int nchecks = 0;
  std::string section;
  std::string failures;
  auto check = [&](bool ok, const std::string& what) {
    ++nchecks;
    if(!ok) {
      ++nFailed;
      std::string msg = "usvg " + section + ": FAIL: " + what;
      PLATFORM_LOG("%s\n", msg.c_str());
      failures += msg + "\n";
    }
  };

  // parse document w/ single element (in body) and return first child
  std::unique_ptr<SvgDocument> doc;
  auto first = [&](const std::string& body) -> SvgNode* {
    doc.reset(parseSvg(svgDoc(body)));
    if(!doc || doc->children().empty()) return NULL;
    return doc->children().front();
  };

  // colors
  section = "colors";
  {
    struct { const char* s; Color c; } cases[] = {
      {"red", Color(255, 0, 0)}, {"Red", Color(255, 0, 0)}, {"  blue ", Color(0, 0, 255)},
      {"cornflowerblue", Color(100, 149, 237)}, {"#f80", Color(255, 136, 0)}, {"#FF8800", Color(255, 136, 0)},
      {"#0a0b0c", Color(10, 11, 12)}, {"rgb(1, 2, 3)", Color(1, 2, 3)}, {"rgb(1,2,3)", Color(1, 2, 3)},
      {"RGB(1 2 3)", Color(1, 2, 3)}, {"rgb(100%, 0%, 50%)", Color(255, 0, 128)},
      {"rgba(10, 20, 30, 0.5)", Color(10, 20, 30, 128)}, {"none", Color::NONE},
    };
    for(auto& c : cases) {
      Color res = parseColor(c.s);
      check(res == c.c, fstring("parseColor(\"%s\") = %s, expected %s", c.s, str(res).c_str(), str(c.c).c_str()));
    }
    for(const char* bad : {"", "#12", "#12345", "notacolor", "rgb(1, 2)", "inherit"}) {
      Color res = parseColor(bad, Color::INVALID_COLOR);
      check(res == Color::INVALID_COLOR, fstring("parseColor(\"%s\") = %s, expected default", bad, str(res).c_str()));
    }
  }

  // lengths
  section = "lengths";
  {
    struct { const char* s; real val; SvgLength::Units u; } cases[] = {
      {"10", 10, SvgLength::PX}, {"10px", 10, SvgLength::PX}, {" 2.5 ", 2.5, SvgLength::PX},
      {"-.5", -0.5, SvgLength::PX}, {"1e1", 10, SvgLength::PX}, {"1.5E-1px", 0.15, SvgLength::PX},
      {"12pt", 12, SvgLength::PT}, {"1in", 72, SvgLength::PT}, {"25.4mm", 72, SvgLength::PT},
      {"2.54cm", 72, SvgLength::PT}, {"1pc", 12, SvgLength::PT}, {"50%", 50, SvgLength::PERCENT},
      {"2em", 2, SvgLength::EM},
    };
    for(auto& c : cases) {
      SvgLength len = parseLength(c.s);
      check(near(len.value, c.val) && len.units == c.u, fstring("parseLength(\"%s\") = %g (units %d), expected %g (%d)",
          c.s, len.value, int(len.units), c.val, int(c.u)));
    }
    // document size w/ units
    doc.reset(parseSvg("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2in\" height=\"30mm\"/>"));
    check(doc && near(doc->width().px(), 2*SvgLength::defaultDpi, 0.01), "width=\"2in\" -> " + (doc ? std::to_string(doc->width().px()) : "NULL"));
    check(doc && near(doc->height().px(), 30/25.4*SvgLength::defaultDpi, 0.01), "height=\"30mm\" -> " + (doc ? std::to_string(doc->height().px()) : "NULL"));
  }

  // transforms
  section = "transforms";
  {
    struct { const char* tf; Point in; Point out; } cases[] = {
      {"translate(10)", {1, 2}, {11, 2}}, {"translate(10 20)", {1, 2}, {11, 22}}, {"translate(10,20)", {1, 2}, {11, 22}},
      {"scale(2)", {1, 2}, {2, 4}}, {"scale(2,3)", {1, 2}, {2, 6}}, {"rotate(90)", {1, 0}, {0, 1}},
      {"rotate(90 10 10)", {10, 0}, {20, 10}}, {"rotate(-90, 10, 10)", {10, 0}, {0, 10}},
      {"skewX(45)", {0, 10}, {10, 10}}, {"skewY(45)", {10, 0}, {10, 10}},
      {"matrix(1 2 3 4 5 6)", {1, 1}, {9, 12}}, {"matrix(1,2,3,4,5,6)", {1, 1}, {9, 12}},
      // transform list: applied right to left (to point)
      {"translate(10 0) scale(2)", {1, 1}, {12, 2}}, {"scale(2) translate(10 0)", {1, 1}, {22, 2}},
      {"translate(10,0),rotate(90)", {1, 0}, {10, 1}}, {"  translate( 5 , 5 )  ", {0, 0}, {5, 5}},
      {"translate(1e1 -5e-1)", {0, 0}, {10, -0.5}},
    };
    for(auto& c : cases) {
      SvgNode* g = first(fstring("<g transform=\"%s\"/>", c.tf));
      Point res = g ? g->getTransform().map(c.in) : Point(NaN, NaN);
      check(near(res, c.out), fstring("transform=\"%s\": %s -> %s, expected %s", c.tf, str(c.in).c_str(),
          str(res).c_str(), str(c.out).c_str()));
    }
    // invalid transform: parsing stops at error (transforms before error are kept)
    SvgNode* g = first("<g transform=\"translate(10) foo(1) scale(2)\"/>");
    check(g && near(g->getTransform().map(Point(1, 1)), Point(11, 1)), "transform w/ invalid component");
    // total transform through nested groups and nested <svg> w/ viewBox
    g = first("<g transform=\"translate(100 0)\"><svg x=\"10\" y=\"10\" width=\"100\" height=\"100\" viewBox=\"0 0 10 10\">"
        "<rect id=\"r\" width=\"1\" height=\"1\"/></svg></g>");
    SvgNode* r = findId(doc.get(), "r");
    Point tp = r ? r->totalTransform().map(Point(1, 1)) : Point(NaN, NaN);
    check(near(tp, Point(120, 20)), "totalTransform through <g> and nested <svg viewBox>: (1,1) -> " + str(tp));
  }

  // path data
  section = "path data";
  {
    struct { const char* d; const char* expected; } cases[] = {
      {"M10 20 L30 40", "M10,20 L30,40"},
      {"M10,20L30,40", "M10,20 L30,40"},
      {"m10 20 l20 20", "M10,20 L30,40"},
      {"M0 0 H10 V10 H0 Z", "M0,0 L10,0 L10,10 L0,10 L0,0"},
      {"M0 0 h10 v10 h-10 z", "M0,0 L10,0 L10,10 L0,10 L0,0"},
      // implicit lineto after moveto, repeated args
      {"M0 0 10 0 10 10", "M0,0 L10,0 L10,10"},
      {"m0 0 10 0 0 10", "M0,0 L10,0 L10,10"},
      {"M0 0 H10 20 V5 10", "M0,0 L10,0 L20,0 L20,5 L20,10"},
      // compact numbers: '-' and '.' start a new number, exponents
      {"M0-1.5.5.5", "M0,-1.5 L0.5,0.5"},
      {"M1e1 2E1L-1e-1-2", "M10,20 L-0.1,-2"},
      {"M+1 +2", "M1,2"},
      // moveto after closepath: relative to start of previous subpath
      {"M10 10 h10 v10 z m5 5 h1", "M10,10 L20,10 L20,20 L10,10 M15,15 L16,15"},
      // relative command after closepath
      {"M10 10 h10 z l5 5", "M10,10 L20,10 L10,10 L15,15"},
      {"M0 0 Q10 10 20 0", "M0,0 Q10,10 Q20,0"},
      {"M0 0 C0 10 10 10 10 0", "M0,0 C0,10 C10,10 C10,0"},
      // smooth curves: reflected control point, or current point if previous command wasn't same type
      {"M0 0 C0 10 10 10 10 0 S20 -10 20 0", "M0,0 C0,10 C10,10 C10,0 C10,-10 C20,-10 C20,0"},
      {"M0 0 S10 10 20 0", "M0,0 C0,0 C10,10 C20,0"},
      {"M0 0 Q5 10 10 0 T20 0", "M0,0 Q5,10 Q10,0 Q15,-10 Q20,0"},
      {"M0 0 T10 0", "M0,0 Q0,0 Q10,0"},
      {"M0 0 q5 10 10 0 t10 0", "M0,0 Q5,10 Q10,0 Q15,-10 Q20,0"},
    };
    for(auto& c : cases) {
      SvgNode* node = first(fstring("<path d=\"%s\"/>", c.d));
      std::string res = node && node->type() == SvgNode::PATH ? pathStr(*static_cast<SvgPath*>(node)->path()) : "NULL";
      check(res == c.expected, fstring("d=\"%s\": %s, expected %s", c.d, res.c_str(), c.expected));
    }
    // arcs: check end points and bounds
    struct { const char* d; Point end; Rect bbox; } arcs[] = {
      {"M0 0 A10 10 0 0 1 20 0", {20, 0}, Rect::ltrb(0, -10, 20, 0)},  // upper semicircle (sweep=1, y down)
      {"M0 0 A10 10 0 0 0 20 0", {20, 0}, Rect::ltrb(0, 0, 20, 10)},
      {"M0 0 a10 10 0 0 1 20 0", {20, 0}, Rect::ltrb(0, -10, 20, 0)},
      {"M0 0 A1 1 0 0 1 20 0", {20, 0}, Rect::ltrb(0, -10, 20, 0)},  // radii too small: scaled up
      {"M0 0 A10 5 90 0 1 0 20", {0, 20}, Rect::ltrb(0, 0, 5, 20)},  // rotated ellipse
      {"M0 0 A0 10 0 0 1 20 0", {20, 0}, Rect::ltrb(0, 0, 20, 0)},  // zero radius: straight line
      {"M5 5 A10 10 0 0 1 5 5", {5, 5}, Rect::ltrb(5, 5, 5, 5)},  // same endpoints: omitted
      // compact arc flags (as written by svgo and other minifiers)
      {"M0 0 A10 10 0 0120 0", {20, 0}, Rect::ltrb(0, -10, 20, 0)},
      {"M0 0 a10,10,0,0,1,20,0", {20, 0}, Rect::ltrb(0, -10, 20, 0)},
      {"M0 0 a10 10 0 01 20 0 10 10 0 1 1-20 0", {0, 0}, Rect::ltrb(0, -10, 20, 10)},  // repeated args, '-' separator
      {"M0 0 A10 10 0 1.5 20 0", {0, 0}, Rect::ltrb(0, 0, 0, 0)},  // invalid flag: error
    };
    for(auto& c : arcs) {
      SvgNode* node = first(fstring("<path d=\"%s\"/>", c.d));
      if(!node || node->type() != SvgNode::PATH) { check(false, fstring("d=\"%s\" not parsed", c.d)); continue; }
      Path2D* path = static_cast<SvgPath*>(node)->path();
      Point end = path->empty() ? Point(NaN, NaN) : path->point(path->size() - 1);
      Rect bbox = path->toFlat().getBBox();
      check(near(end, c.end, 1E-2) && near(bbox, c.bbox, 0.05), fstring("d=\"%s\": end %s, bbox %s; expected end %s, bbox %s",
          c.d, str(end).c_str(), str(bbox).c_str(), str(c.end).c_str(), str(c.bbox).c_str()));
    }
    // errors: path is kept up to the error
    for(const char* d : {"M0 0 L10 0 X 20 20", "M0 0 L10 0 L20", "M0 0 L10 0 #"}) {
      SvgNode* node = first(fstring("<path d=\"%s\"/>", d));
      std::string res = node ? pathStr(*static_cast<SvgPath*>(node)->path()) : "NULL";
      check(res == "M0,0 L10,0", fstring("d=\"%s\" (error): %s, expected M0,0 L10,0", d, res.c_str()));
    }
    // other shapes
    SvgNode* node = first("<polygon points=\"0,0 10,0 10,10\"/>");
    check(node && pathStr(*static_cast<SvgPath*>(node)->path()) == "M0,0 L10,0 L10,10 L0,0", "polygon points");
    node = first("<polyline points=\"0 0,10 0 10 10 20\"/>");  // odd number of coords: last ignored
    check(node && pathStr(*static_cast<SvgPath*>(node)->path()) == "M0,0 L10,0 L10,10", "polyline points w/ odd count");
    node = first("<line x1=\"1\" y1=\"2\" x2=\"3\" y2=\"4\"/>");
    check(node && pathStr(*static_cast<SvgPath*>(node)->path()) == "M1,2 L3,4", "line");
    node = first("<circle cx=\"10\" cy=\"20\" r=\"5\"/>");
    check(node && near(static_cast<SvgPath*>(node)->path()->toFlat().getBBox(), Rect::ltrb(5, 15, 15, 25), 0.05), "circle bbox");
    node = first("<ellipse cx=\"10\" cy=\"20\" rx=\"5\" ry=\"2\"/>");
    check(node && near(static_cast<SvgPath*>(node)->path()->toFlat().getBBox(), Rect::ltrb(5, 18, 15, 22), 0.05), "ellipse bbox");
    node = first("<rect x=\"1\" y=\"2\" width=\"10\" height=\"20\" rx=\"3\"/>");
    check(node && node->type() == SvgNode::RECT && static_cast<SvgRect*>(node)->getRadii() == std::make_pair(real(3), real(3)),
        "rect rx w/o ry: ry = rx");
    node = first("<rect x=\"1\" y=\"2\" width=\"10\" height=\"20\" ry=\"4\"/>");
    check(node && node->type() == SvgNode::RECT && static_cast<SvgRect*>(node)->getRadii() == std::make_pair(real(4), real(4)),
        "rect ry w/o rx: rx = ry");
  }

  // CSS cascade
  section = "css";
  {
    auto fill = [&](const char* id) {
      SvgNode* n = doc ? doc->namedNode(id) : NULL;
      return n ? n->getColorAttr("fill") : Color::INVALID_COLOR;
    };
    auto checkFill = [&](const char* id, Color expected, const char* what) {
      Color c = fill(id);
      check(c == expected, fstring("%s: #%s fill %s, expected %s", what, id, str(c).c_str(), str(expected).c_str()));
    };
    const Color R(255, 0, 0), G(0, 128, 0), B(0, 0, 255), Y(255, 255, 0);
    first("<style>rect { fill: green; }</style><rect id=\"a\" fill=\"red\"/><rect id=\"b\" style=\"fill: blue\"/>");
    checkFill("a", G, "CSS overrides presentation attribute");
    checkFill("b", B, "style attribute overrides CSS");
    first("<style>#a { fill: red; } .c { fill: green; } rect { fill: blue; }</style>"
        "<rect id=\"a\" class=\"c\"/><rect id=\"b\" class=\"c\"/><rect id=\"d\"/>");
    checkFill("a", R, "id selector beats class");
    checkFill("b", G, "class selector beats type");
    checkFill("d", B, "type selector");
    first("<style>.c { fill: red; } .d { fill: green; } .d { fill: blue; }</style><rect id=\"a\" class=\"c d\"/>");
    checkFill("a", B, "same specificity: last rule wins");
    first("<style>.c.d { fill: red; } .x, #b { fill: green; } * { fill: blue; }</style>"
        "<rect id=\"a\" class=\"c d\"/><rect id=\"b\" class=\"c\"/><rect id=\"e\" class=\"d\"/><rect id=\"f\" class=\"x\"/>");
    checkFill("a", R, "compound selector");
    checkFill("b", G, "selector list");
    checkFill("e", B, "universal selector (compound needs both classes)");
    checkFill("f", G, "selector list (first)");
    first("<style>.p rect { fill: red; } .p > rect { fill: green; } g g > .q { fill: blue; }</style>"
        "<g class=\"p\"><rect id=\"a\"/><g><rect id=\"b\"/><rect id=\"c\" class=\"q\"/></g></g><rect id=\"d\" fill=\"#ff0\"/>");
    checkFill("a", G, "child combinator");
    checkFill("b", R, "descendant combinator");
    checkFill("c", B, "child and descendant combinators (g g > .q)");
    checkFill("d", Y, "no matching rule");
    first("<style>/* comment */ .a { fill: /* inline comment */ red; } .b{fill:green}</style>"
        "<rect id=\"a\" class=\"a\"/><rect id=\"b\" class=\"b\"/>");
    checkFill("a", R, "comments in stylesheet");
    checkFill("b", G, "no whitespace in rule");
    first("<style><![CDATA[ rect > .a { fill: red; } .a { fill: green; } ]]></style><rect id=\"a\" class=\"a\"/>");
    checkFill("a", G, "CDATA stylesheet");
    // at-rules are not supported, but must not break the rules that follow
    first("<style>@media print { rect { fill: red; } } .a { fill: green; }</style><rect id=\"a\" class=\"a\"/>");
    checkFill("a", G, "rule after @media block");
    first("<style>@import url(foo.css); .a { fill: green; }</style><rect id=\"a\" class=\"a\"/>");
    checkFill("a", G, "rule after @import");
    first("<style>.a { fill: red; } @font-face { font-family: f; src: url(f.ttf); } .a { fill: green; }</style>"
        "<rect id=\"a\" class=\"a\"/>");
    checkFill("a", G, "rule after @font-face");
    // dynamic restyling: changing class
    first("<style>.on { fill: green; }</style><rect id=\"a\" fill=\"red\"/>");
    SvgNode* a = doc ? doc->namedNode("a") : NULL;
    if(a) {
      a->addClass("on");
      checkFill("a", G, "after addClass");
      a->removeClass("on");
      checkFill("a", R, "after removeClass, XML attribute applies again");
      a->setAttribute("fill", "blue");
      checkFill("a", B, "setAttribute");
      a->addClass("on");
      checkFill("a", G, "addClass after setAttribute");
    }
    // other properties from CSS
    first("<style>rect { stroke-width: 3; opacity: 0.5; stroke-dasharray: 1 2; }</style><rect id=\"r\"/>");
    SvgNode* r = doc ? doc->namedNode("r") : NULL;
    check(r && near(r->getFloatAttr("stroke-width"), 3) && near(r->getFloatAttr("opacity"), 0.5),
        fstring("CSS stroke-width %g and opacity %g, expected 3 and 0.5", r ? r->getFloatAttr("stroke-width") : NaN,
        r ? r->getFloatAttr("opacity") : NaN));
    // select() - only simple selectors (tag, .class, #id) are supported
    first("<g class=\"x\"><rect class=\"a\"/><rect class=\"a b\"/></g><rect class=\"a\"/><circle id=\"c\"/>");
    check(doc && doc->select(".a").size() == 3, "select(\".a\")");
    check(doc && doc->select("rect").size() == 3, "select(\"rect\")");
    check(doc && doc->select("#c").size() == 1, "select(\"#c\")");
    check(doc && doc->selectFirst(".b") && doc->selectFirst(".b")->hasClass("a"), "selectFirst(\".b\")");
  }

  // bounds
  section = "bounds";
  {
    auto bounds = [&](const char* id) { SvgNode* n = doc ? doc->namedNode(id) : NULL; return n ? n->bounds() : Rect(); };
    auto checkBounds = [&](const char* id, Rect expected, const char* what, real tol = 0.05) {
      Rect b = bounds(id);
      check(near(b, expected, tol), fstring("%s: #%s bounds %s, expected %s", what, id, str(b).c_str(), str(expected).c_str()));
    };
    first("<rect id=\"a\" x=\"10\" y=\"20\" width=\"30\" height=\"40\"/>"
        "<rect id=\"b\" x=\"10\" y=\"20\" width=\"30\" height=\"40\" stroke=\"black\" stroke-width=\"4\"/>"
        "<rect id=\"c\" x=\"0\" y=\"0\" width=\"30\" height=\"40\" transform=\"translate(100 100) rotate(90)\"/>"
        "<g id=\"g\"><rect x=\"0\" y=\"0\" width=\"10\" height=\"10\"/><circle cx=\"50\" cy=\"50\" r=\"10\"/></g>"
        "<g id=\"g2\" transform=\"scale(2)\"><rect x=\"1\" y=\"1\" width=\"10\" height=\"10\"/>"
        "  <rect x=\"100\" y=\"100\" width=\"10\" height=\"10\" display=\"none\"/></g>"
        "<defs><rect id=\"t\" width=\"10\" height=\"5\"/></defs><use id=\"u\" xlink:href=\"#t\" x=\"20\" y=\"30\"/>"
        "<line id=\"l\" x1=\"0\" y1=\"0\" x2=\"10\" y2=\"0\" stroke=\"black\" stroke-width=\"2\"/>"
        "<path id=\"p\" d=\"M0 0 C0 10 10 10 10 0\"/>"
        "<text id=\"txt\" x=\"10\" y=\"100\" font-size=\"20\">Hello</text>");
    checkBounds("a", Rect::ltwh(10, 20, 30, 40), "rect");
    checkBounds("b", Rect::ltwh(8, 18, 34, 44), "rect w/ stroke");
    checkBounds("c", Rect::ltrb(60, 100, 100, 130), "transformed rect");
    checkBounds("g", Rect::ltrb(0, 0, 60, 60), "group");
    checkBounds("g2", Rect::ltrb(2, 2, 22, 22), "scaled group excluding display=none child");
    checkBounds("u", Rect::ltwh(20, 30, 10, 5), "use");
    // bounds are allowed to be conservative (used for dirty rects and hit testing): stroke is added on all sides
    //  regardless of caps and joins (so not exact for lines and miters), and curves use control points
    auto checkLooseBounds = [&](const char* id, Rect exact, Rect loose, const char* what) {
      Rect b = bounds(id);
      check(b.contains(exact) && loose.contains(b), fstring("%s: #%s bounds %s, expected between %s and %s", what, id,
          str(b).c_str(), str(exact).c_str(), str(loose).c_str()));
    };
    checkLooseBounds("l", Rect::ltrb(0, -1, 10, 1), Rect::ltrb(-1, -1, 11, 1), "horizontal line w/ stroke");
    checkLooseBounds("p", Rect::ltrb(0, 0, 10, 7.5), Rect::ltrb(0, 0, 10, 10), "cubic");
    Rect tb = bounds("txt");
    check(tb.isValid() && tb.left >= 9 && tb.left < 12 && tb.width() > 30 && tb.width() < 70
        && tb.bottom > 95 && tb.bottom < 106 && tb.height() > 12 && tb.height() < 30, "text bounds " + str(tb));
    // bounds update after changes
    SvgNode* a = doc ? doc->namedNode("a") : NULL;
    if(a) {
      a->setAttribute("stroke", "black");
      a->setAttribute("stroke-width", "10");
      checkBounds("a", Rect::ltwh(5, 15, 40, 50), "rect after adding stroke");
      a->setTransform(Transform2D::translating(100, 0));
      checkBounds("a", Rect::ltwh(105, 15, 40, 50), "rect after setTransform");
      static_cast<SvgRect*>(a)->setRect(Rect::ltwh(0, 0, 10, 10));
      checkBounds("a", Rect::ltwh(95, -5, 20, 20), "rect after setRect");
    }
    // changing a <use> target doesn't invalidate the <use>'s cached bounds (debug build asserts), so not checked
  }

  // dirty rect
  section = "dirty rect";
  {
    first("<rect id=\"a\" x=\"10\" y=\"10\" width=\"20\" height=\"20\" fill=\"red\"/>"
        "<rect id=\"b\" x=\"100\" y=\"100\" width=\"20\" height=\"20\" fill=\"blue\"/>"
        "<defs><linearGradient id=\"grad\"><stop offset=\"0\" stop-color=\"red\"/></linearGradient></defs>"
        "<rect id=\"c\" x=\"150\" y=\"10\" width=\"20\" height=\"20\" fill=\"url(#grad)\"/>");
    auto drawAndClear = [&]() {
      renderSvg(doc.get(), 200, 200);
      SvgPainter::calcDirtyRect(doc.get());
      SvgPainter::clearDirty(doc.get());
    };
    if(doc) {
      drawAndClear();
      Rect d = SvgPainter::calcDirtyRect(doc.get());
      check(!d.isValid() || d.width() <= 0 || d.height() <= 0, "no changes: dirty rect " + str(d));
      SvgPainter::clearDirty(doc.get());
      SvgNode* a = doc->namedNode("a");
      a->setAttribute("fill", "green");
      d = SvgPainter::calcDirtyRect(doc.get());
      check(d.contains(Rect::ltwh(10, 10, 20, 20)) && !d.contains(Point(110, 110)), "fill change: dirty rect " + str(d));
      SvgPainter::clearDirty(doc.get());
      a->setTransform(Transform2D::translating(50, 0));
      d = SvgPainter::calcDirtyRect(doc.get());
      check(d.contains(Rect::ltwh(10, 10, 20, 20)) && d.contains(Rect::ltwh(60, 10, 20, 20)), "move: dirty rect " + str(d)
          + " should contain old and new bounds");
      SvgPainter::clearDirty(doc.get());
      SvgNode* b = doc->namedNode("b");
      static_cast<SvgContainerNode*>(b->parent())->removeChild(b);
      d = SvgPainter::calcDirtyRect(doc.get());
      check(d.contains(Rect::ltwh(100, 100, 20, 20)), "remove node: dirty rect " + str(d));
      delete b;
      drawAndClear();
      SvgNode* stop = doc->namedNode("grad") ? static_cast<SvgGradient*>(doc->namedNode("grad"))->stops().front() : NULL;
      if(stop) {
        stop->setAttribute("stop-color", "blue");
        d = SvgPainter::calcDirtyRect(doc.get());
        check(d.contains(Rect::ltwh(150, 10, 20, 20)), "gradient stop change: dirty rect " + str(d));
      }
    }
  }

  // serialization
  section = "writer";
  {
    auto roundtrip = [&](const std::string& body) -> std::string {
      doc.reset(parseSvg(svgDoc(body)));
      return doc ? serialize(doc.get()) : "NULL";
    };
    std::string s = roundtrip("<foo:bar xmlns:foo=\"urn:foo\" a=\"1\"><baz/></foo:bar>");
    check(s.find("<foo:bar") != std::string::npos && s.find("a=\"1\"") != std::string::npos
        && s.find("<baz") != std::string::npos, "unknown element preserved: " + s);
    s = roundtrip("<rect width=\"10\" height=\"10\" data-x=\"5\" inkscape:label=\"lbl\"/>");
    check(s.find("data-x=\"5\"") != std::string::npos && s.find("inkscape:label=\"lbl\"") != std::string::npos,
        "unknown attributes preserved: " + s);
    // comments are not preserved (XML parsed w/ pugi::parse_default, which skips them)
    s = roundtrip("<style>.a { fill: red; }</style><rect class=\"a\" width=\"10\" height=\"10\"/>");
    check(s.find(".a { fill: red; }") != std::string::npos && s.find("class=\"a\"") != std::string::npos
        && s.find("fill=\"") == std::string::npos, "stylesheet preserved, CSS not written as attribute: " + s);
    s = roundtrip("<clipPath id=\"c\"><rect width=\"5\" height=\"5\"/></clipPath><rect clip-path=\"url(#c)\" width=\"10\" height=\"10\"/>");
    check(s.find("<clipPath") != std::string::npos && s.find("clip-path=\"url(#c)\"") != std::string::npos,
        "unsupported clipPath preserved: " + s);
    s = roundtrip("<line x2=\"10\" stroke=\"black\" stroke-dasharray=\"none\"/><line x2=\"10\" stroke=\"black\" stroke-dasharray=\"2,3\"/>");
    check(s.find("stroke-dasharray=\"none\"") != std::string::npos && s.find("stroke-dasharray=\"2 3\"") != std::string::npos,
        "stroke-dasharray: " + s);
    s = roundtrip("<text x=\"1\" y=\"2\">a &lt; b &amp; c</text>");
    check(s.find("a &lt; b &amp; c") != std::string::npos, "text escaped: " + s);
    s = roundtrip("<text x=\"1\" y=\"2\">A<tspan fill=\"red\">B</tspan>C</text>");
    check(s.find(">A<tspan") != std::string::npos && s.find(">B</tspan>C</text>") != std::string::npos, "tspan: " + s);
    s = roundtrip("<rect x=\"0.1\" y=\"1e-9\" width=\"10.123456789\" height=\"1e6\"/>");
    check(s.find("e-") == std::string::npos && s.find("x=\"0.1\"") != std::string::npos
        && s.find("height=\"1000000\"") != std::string::npos, "number formatting: " + s);
    s = roundtrip("<image width=\"10\" height=\"10\" xlink:href=\"missing.png\"/>");
    check(s.find("href=\"missing.png\"") != std::string::npos, "href of <image> which failed to load preserved: " + s);
    s = roundtrip("<circle cx=\"5\" cy=\"6\" r=\"0\"/>");
    check(s.find("<circle") != std::string::npos && s.find("cx=\"5\"") != std::string::npos && s.find("cy=\"6\"") != std::string::npos,
        "circle w/ zero radius preserved: " + s);
    // gradient attributes: stops inherited via href, spreadMethod (not supported for rendering, but should be kept)
    s = roundtrip("<linearGradient id=\"a\"><stop offset=\"0\" stop-color=\"red\"/></linearGradient>"
        "<linearGradient id=\"b\" xlink:href=\"#a\" spreadMethod=\"reflect\"/>");
    check(s.find("href=\"#a\"") != std::string::npos, "gradient href preserved: " + s);
    check(s.find("spreadMethod=\"reflect\"") != std::string::npos, "gradient spreadMethod preserved: " + s);
    // repeated saving doesn't change colors
    s = roundtrip("<rect width=\"10\" height=\"10\" fill=\"rgba(0,0,0,0.25)\"/>");
    std::unique_ptr<SvgDocument> d2(parseSvg(s));
    std::string s2 = d2 ? serialize(d2.get()) : "NULL";
    check(s2 == s, "rgba() alpha changes when saved again: " + s + " -> " + s2);
    // SVG font
    s = roundtrip("<defs><font horiz-adv-x=\"313\"><font-face font-family=\"f\" units-per-em=\"1000\"/>"
        "<glyph unicode=\"S\" horiz-adv-x=\"385\" d=\"M0 0 L10 0 L10 10 z\"/></font></defs>");
    check(s.find("<font horiz-adv-x=\"313\"") != std::string::npos || s.find(" horiz-adv-x=\"313\"") != std::string::npos,
        "font horiz-adv-x preserved: " + s);
    // clone serializes identically
    std::string src = svgDoc("<defs><linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"red\"/></linearGradient></defs>"
        "<g id=\"x\" transform=\"translate(1 2)\"><rect width=\"10\" height=\"10\" fill=\"url(#g)\"/></g>"
        "<use xlink:href=\"#x\" x=\"5\"/><text x=\"1\" y=\"2\">t<tspan>u</tspan></text>");
    doc.reset(parseSvg(src));
    if(doc) {
      std::unique_ptr<SvgDocument> copy(doc->clone());
      check(serialize(copy.get()) == serialize(doc.get()), "clone() serializes identically");
    }
  }

  // malformed and unusual input - mainly checking that nothing crashes
  section = "robustness";
  {
    SvgParser parser;
    std::unique_ptr<SvgDocument> d(parser.parseString(""));
    check(!d, "empty string");
    d.reset(SvgParser().parseString("<html><body/></html>"));
    check(!d, "non-SVG root element");
    SvgParser p2;
    d.reset(p2.parseString(svgDoc("<g><rect width=\"10\" height=\"10\"/>").c_str()));  // unclosed <g>
    check(p2.hasErrors(), "unclosed element reported as error");
    for(const char* body : {
        "<use xlink:href=\"#missing\"/>",
        "<rect width=\"10\" height=\"10\" fill=\"url(#missing)\"/>",
        "<rect width=\"10\" height=\"10\" fill=\"url(#r)\" id=\"r\"/>",  // paint server is not a gradient
        "<g id=\"self\"><use xlink:href=\"#self\"/></g>",  // recursive use
        "<use id=\"u1\" xlink:href=\"#u2\"/><use id=\"u2\" xlink:href=\"#u1\"/>",
        "<defs><g id=\"a\"><rect width=\"5\" height=\"5\"/><use xlink:href=\"#b\"/></g>"
          "<g id=\"b\"><use xlink:href=\"#a\" x=\"5\"/></g></defs><use xlink:href=\"#a\"/>",
        "<linearGradient id=\"g1\" xlink:href=\"#g2\"/><linearGradient id=\"g2\" xlink:href=\"#g1\"/>"
          "<rect width=\"10\" height=\"10\" fill=\"url(#g1)\"/>",
        "<linearGradient id=\"g\"/><rect width=\"10\" height=\"10\" fill=\"url(#g)\"/>",  // no stops
        "<rect width=\"-10\" height=\"10\"/><rect width=\"0\" height=\"10\"/><circle r=\"-5\"/><ellipse rx=\"0\" ry=\"5\"/>",
        "<polygon points=\"\"/><polyline points=\"1\"/><path d=\"\"/><path d=\"Z\"/><path d=\"L 10 10\"/>",
        "<text></text><text x=\"1\"><tspan/></text><text><textPath xlink:href=\"#missing\">x</textPath></text>",
        "<svg width=\"0\" height=\"0\"><rect width=\"10\" height=\"10\"/></svg>",
        "<svg viewBox=\"0 0 0 0\"><rect width=\"10\" height=\"10\"/></svg>",
        "<image width=\"10\" height=\"10\" xlink:href=\"data:image/png;base64,AAAA\"/>",  // undecodable
        "<image width=\"10\" height=\"10\" xlink:href=\"missing.png\"/>",
        "<pattern id=\"p\" width=\"0\" height=\"0\"/><rect width=\"10\" height=\"10\" fill=\"url(#p)\"/>",
        "<rect width=\"10\" height=\"10\" stroke=\"black\" stroke-dasharray=\"0 0\"/>",
        "<rect width=\"10\" height=\"10\" stroke=\"black\" stroke-dasharray=\"-5 5\"/>",
        "<rect width=\"10\" height=\"10\" transform=\"scale(0)\"/>",
        "<style>{ fill: red } rect { fill: } .a { : red } }}} {{</style><rect class=\"a\" width=\"10\" height=\"10\"/>",
    }) {
      std::string src = svgDoc(body);
      std::unique_ptr<SvgDocument> dd(parseSvg(src));
      if(!dd) { check(false, fstring("parse failed: %s", body)); continue; }
      renderSvg(dd.get(), 50, 50);
      dd->bounds();
      serialize(dd.get());
    }
    // deep nesting
    std::string deep;
    for(int ii = 0; ii < 500; ++ii) deep += "<g transform=\"translate(0.01)\">";
    deep += "<rect width=\"10\" height=\"10\"/>";
    for(int ii = 0; ii < 500; ++ii) deep += "</g>";
    d.reset(parseSvg(svgDoc(deep)));
    SvgNode* deepRect = d ? d->selectFirst("rect") : NULL;
    check(deepRect && near(deepRect->bounds(), Rect::ltwh(5, 0, 10, 10), 0.01), "deeply nested groups: bounds "
        + (deepRect ? str(deepRect->bounds()) : "NULL"));
    if(d) renderSvg(d.get(), 50, 50);
  }

  // simple pixel checks of rendering (independent of reference images)
  section = "render";
  {
    first("<rect x=\"10\" y=\"10\" width=\"20\" height=\"20\" fill=\"red\"/>"
        "<rect x=\"40\" y=\"10\" width=\"20\" height=\"20\" fill=\"blue\" opacity=\"0.5\"/>"
        "<rect x=\"70\" y=\"10\" width=\"20\" height=\"20\" fill=\"none\" stroke=\"black\" stroke-width=\"4\"/>"
        "<g fill=\"green\"><rect x=\"100\" y=\"10\" width=\"20\" height=\"20\"/></g>"
        "<rect x=\"130\" y=\"10\" width=\"20\" height=\"20\" fill=\"red\" display=\"none\"/>"
        "<path d=\"M10 50 h40 v40 h-40 z M20 60 h20 v20 h-20 z\" fill=\"black\" fill-rule=\"evenodd\"/>"
        "<path d=\"M60 50 h40 v40 h-40 z M70 60 h20 v20 h-20 z\" fill=\"black\"/>"
        "<defs><linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"#000\"/><stop offset=\"1\" stop-color=\"#fff\"/>"
        "</linearGradient></defs><rect x=\"110\" y=\"50\" width=\"80\" height=\"20\" fill=\"url(#g)\"/>"
        "<svg x=\"10\" y=\"100\" width=\"40\" height=\"40\" viewBox=\"0 0 4 4\"><rect x=\"2\" y=\"2\" width=\"2\" height=\"2\" fill=\"blue\"/></svg>");
    if(doc) {
      Image img = renderSvg(doc.get(), 200, 200);
      struct { int x, y; Color c; const char* what; } px[] = {
        {20, 20, Color(255, 0, 0), "red rect"}, {5, 5, Color(255, 255, 255), "background"},
        {50, 20, Color(127, 127, 255), "opacity 0.5"}, {80, 20, Color(255, 255, 255), "fill=none"},
        {71, 20, Color(0, 0, 0), "stroke"}, {110, 20, Color(0, 128, 0), "inherited fill"},
        {140, 20, Color(255, 255, 255), "display=none"}, {30, 70, Color(255, 255, 255), "evenodd hole"},
        {15, 70, Color(0, 0, 0), "evenodd fill"}, {80, 70, Color(0, 0, 0), "nonzero: no hole"},
        {111, 60, Color(0, 0, 0), "gradient start"}, {189, 60, Color(255, 255, 255), "gradient end"},
        {40, 130, Color(0, 0, 255), "viewBox scaled content"}, {20, 110, Color(255, 255, 255), "viewBox empty part"},
      };
      for(auto& p : px) {
        Color c = pixel(img, p.x, p.y);
        check(near(c, p.c, 12), fstring("%s: pixel (%d,%d) %s, expected %s", p.what, p.x, p.y, str(c).c_str(), str(p.c).c_str()));
      }
      Color mid = pixel(img, 150, 60);
      check(mid.red() > 100 && mid.red() < 155, "gradient middle " + str(mid));
    }
  }

  // rendering of supported features which is currently wrong: each case is a small document and the expected
  //  color of some pixels
  section = "render bugs";
  {
    struct PixelCheck { int x, y; Color c; };
    struct { const char* what; const char* body; std::vector<PixelCheck> px; } cases[] = {
      {"userSpaceOnUse linear gradient w/ coordinates of a few hundred or more (Painter::getGradientPaint scales coords by 1000,"
          " exceeding nanovg's gradient extent)",
        "<defs><linearGradient id=\"g\" gradientUnits=\"userSpaceOnUse\" x1=\"0\" y1=\"0\" x2=\"800\" y2=\"0\">"
        "<stop offset=\"0\" stop-color=\"#000\"/><stop offset=\"1\" stop-color=\"#fff\"/></linearGradient></defs>"
        "<rect width=\"200\" height=\"20\" fill=\"url(#g)\"/>",
        {{2, 10, Color(1, 1, 1)}, {100, 10, Color(32, 32, 32)}, {196, 10, Color(62, 62, 62)}}},
      {"gradientTransform",
        "<defs><linearGradient id=\"g\" gradientTransform=\"rotate(90 0.5 0.5)\"><stop offset=\"0\" stop-color=\"#000\"/>"
        "<stop offset=\"1\" stop-color=\"#fff\"/></linearGradient></defs><rect width=\"100\" height=\"100\" fill=\"url(#g)\"/>",
        {{50, 3, Color(8, 8, 8)}, {50, 97, Color(247, 247, 247)}, {3, 50, Color(128, 128, 128)}, {97, 50, Color(128, 128, 128)}}},
      {"objectBoundingBox pattern w/ content not at origin of tile (drawPattern culls w/ unscaled m_cell)",
        "<defs><pattern id=\"p\" width=\"0.5\" height=\"0.5\"><rect x=\"10\" y=\"10\" width=\"10\" height=\"10\""
        " fill=\"#f00\"/></pattern></defs><rect width=\"100\" height=\"100\" fill=\"url(#p)\"/>",
        {{15, 15, Color(255, 0, 0)}, {65, 65, Color(255, 0, 0)}, {5, 5, Color(255, 255, 255)}}},
      {"objectBoundingBox pattern tiles start at user space origin instead of bounding box origin",
        "<defs><pattern id=\"p\" width=\"0.5\" height=\"0.5\"><rect width=\"10\" height=\"10\" fill=\"#f00\"/>"
        "</pattern></defs><rect x=\"30\" y=\"30\" width=\"100\" height=\"100\" fill=\"url(#p)\"/>",
        {{35, 35, Color(255, 0, 0)}, {85, 85, Color(255, 0, 0)}, {45, 45, Color(255, 255, 255)}}},
      {"patternTransform: pattern drawn outside of shape",
        "<defs><pattern id=\"p\" width=\"20\" height=\"20\" patternUnits=\"userSpaceOnUse\" patternTransform=\"translate(15 0)\">"
        "<rect width=\"10\" height=\"20\" fill=\"#f00\"/></pattern></defs><rect width=\"50\" height=\"50\" fill=\"url(#p)\"/>",
        {{20, 25, Color(255, 0, 0)}, {40, 25, Color(255, 0, 0)}, {57, 25, Color(255, 255, 255)}, {5, 25, Color(255, 255, 255)}}},
      {"pattern on non-rectangular shape is clipped to bounding box instead of shape",
        "<defs><pattern id=\"p\" width=\"10\" height=\"10\" patternUnits=\"userSpaceOnUse\"><rect width=\"10\""
        " height=\"10\" fill=\"#f00\"/></pattern></defs><circle cx=\"50\" cy=\"50\" r=\"40\" fill=\"url(#p)\"/>",
        {{50, 50, Color(255, 0, 0)}, {15, 15, Color(255, 255, 255)}, {85, 85, Color(255, 255, 255)}}},
      {"rotated patternTransform covers only part of shape",
        "<defs><pattern id=\"p\" width=\"10\" height=\"10\" patternUnits=\"userSpaceOnUse\" patternTransform=\"rotate(45)\">"
        "<rect width=\"5\" height=\"10\" fill=\"#f00\"/></pattern></defs><rect width=\"100\" height=\"100\" fill=\"url(#p)\"/>",
        {}},  // checked below: about half of each quadrant red (stripes)
      {"fill-opacity on <tspan> doesn't override value from <text>",
        "<text x=\"0\" y=\"80\" font-size=\"100\" fill=\"#000\" fill-opacity=\"0.5\"><tspan fill-opacity=\"1\">|||||</tspan></text>",
        {}},  // checked below: darkest pixel
      {"textPath startOffset: text misplaced",
        "<defs><path id=\"c\" d=\"M10 60 H190\"/></defs><text font-size=\"40\"><textPath xlink:href=\"#c\""
        " startOffset=\"50\">MMM</textPath></text>",
        {}},  // checked below: any ink, starting at x >= 60
    };
    for(auto& c : cases) {
      std::unique_ptr<SvgDocument> d(parseSvg(svgDoc(c.body)));
      if(!d) { check(false, std::string(c.what) + ": parse failed"); continue; }
      Image img = renderSvg(d.get(), 200, 200);
      std::string bad;
      for(const PixelCheck& p : c.px) {
        Color px = pixel(img, p.x, p.y);
        if(!near(px, p.c, 24))
          bad += fstring(" (%d,%d) %s, expected %s;", p.x, p.y, str(px).c_str(), str(p.c).c_str());
      }
      if(c.px.empty()) {
        // text cases: find darkest pixel and leftmost dark pixel
        int darkest = 255, leftmost = 999;
        for(int y = 0; y < img.height; ++y) {
          for(int x = 0; x < img.width; ++x) {
            int l = pixel(img, x, y).luma();
            darkest = std::min(darkest, l);
            if(l < 128) leftmost = std::min(leftmost, x);
          }
        }
        if(StringRef(c.what).startsWith("fill-opacity") && darkest > 16)
          bad = fstring(" darkest pixel %d, expected 0", darkest);
        if(StringRef(c.what).startsWith("rotated")) {
          for(int q = 0; q < 4; ++q) {
            int x0 = (q%2)*50, y0 = (q/2)*50, nred = 0;
            for(int y = y0; y < y0 + 50; ++y) {
              for(int x = x0; x < x0 + 50; ++x) {
                Color px = pixel(img, x, y);
                if(px.red() > 200 && px.green() < 128) ++nred;
              }
            }
            if(nred < 2500*0.35 || nred > 2500*0.65)
              bad += fstring(" quadrant %d: %d%% red, expected ~50%%;", q, nred*100/2500);
          }
        }
        if(StringRef(c.what).startsWith("textPath") && (leftmost == 999 || leftmost < 55))
          bad = leftmost == 999 ? " nothing drawn" : fstring(" text starts at x = %d, expected >= 60", leftmost);
      }
      if(!bad.empty())
        saveImagePNG(img, outPath + "/usvg/bug_" + std::to_string(&c - &cases[0]) + ".png");
      check(bad.empty(), std::string(c.what) + ":" + bad);
    }
  }
  doc.reset();

  // render tests: <name>.svg -> compare to <name>_ref.png
  int nrender = 0, nminor = 0, nupdated = 0;
  std::string renderSummary;
  std::string svgdir = testPath + "/usvg";
  std::string outdir = outPath + "/usvg";
  createPath(outdir);
  const char* renderTests[] = {"shapes", "paint", "gradients", "structure", "text", "unsupported", "css_misc", "use_css"};
  for(const char* name : renderTests) {
    section = std::string("render ") + name;
    std::string svgfile = svgdir + "/" + name + ".svg";
    std::string reffile = svgdir + "/" + name + "_ref.png";
    std::string outbase = outdir + "/" + name;
    // read file ourselves since app sets SvgParser::openStream to load from resources
    std::string svgsrc = readFile(svgfile.c_str());
    SvgParser parser;
    std::unique_ptr<SvgDocument> d(parser.parseString(svgsrc.data(), svgsrc.size()));
    if(!d || parser.hasErrors()) { check(false, "unable to parse " + svgfile); continue; }
    ++nrender;
    int w = int(d->width().px() + 0.5), h = int(d->height().px() + 0.5);
    Image out = renderSvg(d.get(), w, h);
    saveImagePNG(out, outbase + "_out.png");

    Image ref = loadImageFile(reffile);
    ImageCompareResult res = compareImages(ref, out, renderParams);
    if(res.verdict != ImageCompareResult::PASS && updateRefs) {
      saveImagePNG(out, reffile);
      ++nupdated;
      renderSummary += fstring("%s: ref updated (%s)\n", name, ref.isNull() ? "no ref" : res.summary().c_str());
    }
    else if(ref.isNull())
      check(false, "missing reference image " + reffile + " (use --update=all to create)");
    else {
      if(!res.diffImg.isNull())
        saveImagePNG(res.diffImg, outbase + "_diff.png");
      if(res.verdict == ImageCompareResult::MINOR) {
        ++nminor;
        renderSummary += fstring("%s MINOR: %s\n", name, res.summary().c_str());
      }
      check(res.verdict != ImageCompareResult::FAIL, "render differs from " + reffile + ": " + res.summary());
    }

    // save, reload, and compare render and saved text
    std::string saved = serialize(d.get());
    writeFile(outbase + "_out.svg", saved);
    std::unique_ptr<SvgDocument> d2(parseSvg(saved));
    if(!d2) { check(false, "unable to parse saved document " + outbase + "_out.svg"); continue; }
    Image out2 = renderSvg(d2.get(), w, h);
    ImageCompareResult res2 = compareImages(out, out2, renderParams);
    if(res2.verdict != ImageCompareResult::PASS) {
      saveImagePNG(out2, outbase + "_resaved.png");
      if(!res2.diffImg.isNull())
        saveImagePNG(res2.diffImg, outbase + "_resaved_diff.png");
    }
    check(res2.verdict != ImageCompareResult::FAIL, "saved document renders differently: " + res2.summary());
    if(res2.verdict == ImageCompareResult::MINOR)
      renderSummary += fstring("%s: saved document render MINOR: %s\n", name, res2.summary().c_str());
    std::string saved2 = serialize(d2.get());
    if(saved2 != saved)
      writeFile(outbase + "_out2.svg", saved2);
    check(saved2 == saved, "saving reloaded document gives different text (see " + outbase + "_out2.svg)");
  }

  nMinor = nminor;
  nUpdated = nupdated;
  int ms = int(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
  resultStr = renderSummary + fstring("usvg tests: %d checks, %d render tests (%d minor%s) completed in %d ms: %d failed",
      nchecks, nrender, nminor, nupdated ? fstring(", %d refs updated", nupdated).c_str() : "", ms, nFailed);
}
