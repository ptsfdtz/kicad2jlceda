#include "converter.hpp"
#include "font.hpp"
#include <miniz.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace k2e;
namespace {
constexpr std::string_view board=R"pcb(
(kicad_pcb (version 20260206)
 (layers (0 "F.Cu" signal) (4 "In1.Cu" power) (2 "B.Cu" signal) (25 "Edge.Cuts" user))
 (setup (tenting (front yes) (back no)))
 (footprint "Type:A" (layer "B.Cu") (at 5 10 90)
  (property "Reference" "J1" (at 0 -1 0) (layer "B.SilkS")
    (effects (font (size 1 1) (thickness 0.12)) (justify mirror)))
  (pad "SH" thru_hole oval (at 2 -1 90) (size 1 2) (drill oval .7 1.5)
   (layers "*.Cu" "B.Mask" "B.Paste") (net "/GND"))
  (pad "SH" smd roundrect (at 2 3 90) (size 1 1) (layers "B.Cu" "B.Mask")
   (roundrect_rratio 0.25) (net "/GND")))
 (footprint "Type:A" (layer "B.Cu") (at 5 20 90)
  (pad "SH" thru_hole oval (at 2 -1 90) (size 1 2) (drill oval .7 1.5)
   (layers "*.Cu" "B.Mask" "B.Paste") (net "/GND"))
  (pad "SH" smd roundrect (at 2 3 90) (size 1 1) (layers "B.Cu" "B.Mask" "B.Paste")
   (roundrect_rratio 0.25) (net "/GND")))
 (segment (start 5 10) (end 6 10) (width .2) (layer "B.Cu") (net "/GND"))
 (via (at 6 10) (size .4) (drill .2) (layers "F.Cu" "B.Cu") (net "/GND"))
 (zone (net "/GND") (layer "B.Cu") (priority 2) (min_thickness .17)
  (connect_pads yes (clearance .2)) (fill yes (island_removal_mode 0))
  (polygon (pts (xy 1 2) (xy 3 2) (xy 3 4) (xy 1 4)))
  (filled_polygon (layer "B.Cu") (pts (xy 1 2) (xy 3 2) (xy 3 4) (xy 1 4))))
 (gr_rect (start 0 0) (end 30 30) (stroke (width .05) (type default)) (fill none) (layer "Edge.Cuts"))
 (gr_text "Hi" (at 6 11) (layer "F.SilkS") (effects (font (size 1 1) (thickness .15))))
)
)pcb";
void expect(bool pass,const char* description) {
    if (!pass) throw std::runtime_error(description);
}
bool near(double a,double b) { return std::abs(a-b)<1e-7; }
const Record& first(const Document& doc,std::string_view type) {
    const auto r=std::find_if(doc.rows.begin(),doc.rows.end(),
                              [&](const auto& row){return row.type==type;});
    if (r==doc.rows.end()) throw std::runtime_error("record not found: "+std::string(type));
    return *r;
}
void parser() {
    const auto parsed=parse("\xef\xbb\xbf(kicad_pcb ; comment\n (version 20211014) (net 1 \"雪\\\\\\\"a\"))");
    expect(parsed.tag()=="kicad_pcb","root tag");
    expect(parsed.number("version")==20211014,"board version");
    expect(parsed.get("net").at(2)=="雪\\\"a","UTF-8 and escapes");
    bool rejected=false;
    try { (void)parse("(a (b)"); } catch (const std::exception&) { rejected=true; }
    expect(rejected,"reject malformed S-expression");
    expect(decimal("",7.0)==7.0,"empty number uses caller fallback");
    expect(decimal("+1.25e+2")==125.0 && decimal("-.5")==-0.5,"signed finite decimals");
    for (const std::string_view invalid : {"+-2", "++2", "+", "--1", "0.1mm", "1e", "inf", "nan"}) {
        rejected=false;
        try { (void)decimal(invalid); } catch (const std::runtime_error&) { rejected=true; }
        expect(rejected,"reject invalid number");
    }
    expect(parse("(root ; line one\r (child \"你好\"))").value("child")=="你好",
           "a comment ends at a carriage return");
    expect(parse("(root # first\r\n (child \"你好\") ; end\n)").value("child")=="你好",
           "mixed line endings");
}
void geometry() {
    auto p=arc({1,0},{0,-1},{-1,0});
    expect(p.front()==Point{1,0} && p.back()==Point{-1,0} && p[p.size()/2].y<-.99,"arc direction");
    expect(near(mil(.0254),1),"mm to mil scale");
    expect(near(eda({1,2}).y,-mil(2)),"Y inversion");
    p=rounded_rectangle({1,2},.5);
    const auto top=std::max_element(p.begin(),p.end(),[](auto a,auto b){return a.y<b.y;});
    expect(near(top->y,1),"obround bounds");
    Text t;
    t.value="A";
    t.size={1,1};
    t.width=.15;
    const auto strokes=text_strokes(t);
    expect(strokes.size()>=2,"embedded glyph");
    t.mirror=true;
    const auto mirror=text_strokes(t);
    expect(near(strokes[0][0].x,-mirror[0][0].x),"glyph mirror");
}
void convert_exact() {
    const auto r=convert(parse(board),"示例");
    const auto& p=r.project;
    expect(r.summary.components==2 && r.summary.footprints==2,"paste participates in footprint identity");
    expect(r.summary.bindings==4 && r.summary.tracks==1 && r.summary.vias==1 &&
           r.summary.fills==1 && r.summary.stencil_windows==2 && r.summary.outlines==1,"source counts");
    const auto& pad=first(p.libraries[0].second,"PAD").body;
    expect(near(pad.at("centerX"),mil(2)) && near(pad.at("centerY"),-mil(1)),"back footprint local mirror");
    expect(pad["hole"]["holeType"]=="SLOT" && near(pad["hole"]["height"],mil(.7)),"slot geometry");
    expect(pad["bottomSolderExpansion"]==-1000 && pad["topSolderExpansion"]==0,"mirrored mask");
    expect(first(p.pcb,"VIA").body["topSolderExpansion"]==-1000,"via tenting");
    const auto& roundrect=p.libraries[0].second.rows.at(4).body;
    expect(roundrect.at("defaultPad").at("radius")==50,"round-rect radius scale");
    expect(roundrect.at("topPasteExpansion")==-1000,"SMD paste disabled");
    const auto outline=std::find_if(p.pcb.rows.begin(),p.pcb.rows.end(),[](const auto& r){ return r.type=="POLY" && r.body.at("layerId")==11; });
    expect(outline!=p.pcb.rows.end(),"board outline record");
    const auto& out=outline->body;
    expect(out.at("polyType")=="BOARD_OUTLINE","board outline");
    const auto profile=p.index().at("profile");
    expect(profile.at("pcbs").contains(p.pcb.id) && profile.at("boards").contains(p.board.id),"PCB UUID index");
    const auto archive=p.archive();
    mz_zip_archive zip{};
    expect(mz_zip_reader_init_mem(&zip,archive.data(),archive.size(),0)!=0,"archive opens");
    expect(mz_zip_validate_archive(&zip,0)!=0,"ZIP CRC");
    expect(mz_zip_reader_locate_file(&zip,"project2.json",nullptr,0)>=0,"project metadata entry");
    expect(mz_zip_reader_get_num_files(&zip)==3,"archive member count");
    mz_zip_reader_end(&zip);
}
void hollow_pad() {
    const auto r=convert(parse(R"pcb(
(kicad_pcb (version 20260206)
 (layers (0 "F.Cu" signal) (2 "B.Cu" signal))
 (footprint "hollow" (layer "B.Cu") (at 4 7 180)
   (pad "3" smd custom (at .7 -.7 90) (size .2 .2) (layers "B.Cu" "B.Mask")
    (net "GND") (options (anchor circle))
    (primitives (gr_circle (center 0 .7) (end .7 .7) (width .2) (fill no)))))
 (gr_rect (start 0 0) (end 20 20) (layer "Edge.Cuts"))
)
)pcb"),"hollow");
    expect(r.summary.bindings==1,"custom pad has one bound island");
    const auto& footprint=r.project.libraries.front().second;
    const auto& pad=first(footprint,"PAD").body;
    expect(pad["padAngle"]==0 && pad["defaultPad"]["padType"]=="POLYGON","custom polygon");
    const auto& mask=first(r.project.pcb,"FILL").body;
    expect(mask["layerId"]==6 && mask["path"].size()==2,"mask retains the annular hole");
}

void editable_and_legacy() {
    Options options;
    options.pour=PourMode::editable;
    options.silk=SilkMode::text;
    const auto r=convert(parse(board),"editable",options,Json::parse(R"({
        "net_settings":{
          "classes":[{"name":"Default","clearance":0.15},{"name":"Power","clearance":0.23,"track_width":0.4}],
          "netclass_patterns":[{"pattern":"/*","netclass":"Power"}]
        }
    })"));
    const auto& pour=first(r.project.pcb,"POUR").body;
    bool class_rule=false, zone_rule=false;
    for (const auto& record : r.project.pcb.rows) {
        if (record.type!="RULE_SELECTOR" || !record.body.contains("ruleKeyValue")) continue;
        const auto id=Json::parse(record.id).at(1);
        if (id[0]=="NET" && id[1]=="/GND")
            class_rule=record.body["ruleKeyValue"]["SAFE"]=="KiCad Power" && record.body["copperValue"].contains("COPPER");
        if (id[0]=="POUR") zone_rule=record.body["copperValue"].contains("COPPER");
    }
    expect(class_rule && zone_rule,"netclass and zone selectors");
    expect(pour.at("pourType").at("fineness")==0 && near(pour["width"],mil(.17)),"editable pour rule");
    expect(first(r.project.pcb,"STRING").body.at("layerId")==4,"native silkscreen");
    const auto legacy=convert(parse(R"((kicad_pcb (version 20211014)
        (layers (0 "F.Cu" signal) (31 "B.Cu" signal))
        (net 0 "") (net 1 "N") (segment (start 1 2) (end 2 3) (width .25) (layer "F.Cu") (net 1))))"),"legacy");
    expect(first(legacy.project.pcb,"LINE").body["netName"]=="N","legacy net ID");
    bool rejected=false;
    try {
        (void)convert(parse(R"((kicad_pcb (version 20260206)
         (gr_line (start 0 0) (end 1 0) (layer "Edge.Cuts"))))"),"open-outline");
    } catch (const std::exception&) { rejected=true; }
    expect(rejected,"open outline must fail");
}
}
int main() {
    try {
        parser();
        geometry();
        convert_exact();
        hollow_pad();
        editable_and_legacy();
        std::cout << "5 C++ test groups passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
