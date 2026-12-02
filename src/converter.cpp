#include "converter.hpp"
#include "font.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace k2e {
namespace {
#include "pcb_defaults.inc"

using Transform = std::function<Point(Point)>;
constexpr double disabled = -1000;
const Json object = Json::object();
const Json array = Json::array();

bool enabled(const Node& n, std::string_view key) {
    return n.has(key) && n.value(key,"yes") != "no";
}
double degrees(double angle) {
    auto result = std::fmod(angle,360.0);
    if (result<0) result += 360;
    return result;
}
double width(const Node& n, double fallback = 0) {
    return n.number("width",n.get("stroke").number("width",fallback));
}
bool filled(const Node& n) { return n.value("fill")=="yes" || n.value("fill")=="solid"; }
Json common(bool locked = false) {
    return {{"partitionId",""},{"groupId",0},{"locked",locked},{"zIndex",-1}};
}
void fill(Document& doc, int layer, const Paths& contours, const std::string& net = {},
          bool locked = false) {
    if (contours.empty()) return;
    Json paths = array;
    for (const auto& p : contours) paths.push_back(path_json(p,true));
    auto body = common(locked);
    body.update(Json{{"layerId",layer},{"netName",net},{"width",0},{"fillStyle","SOLID"},
                     {"path",std::move(paths)}});
    doc.append("FILL",std::move(body));
}
void line(Document& doc, int layer, Point a, Point b, double w, const std::string& net = {},
          bool locked = false) {
    auto body = common(locked);
    body.update(Json{{"layerId",layer},{"netName",net},{"width",mil(w)},{"startX",a.x},
                     {"startY",a.y},{"endX",b.x},{"endY",b.y}});
    doc.append("LINE",std::move(body));
}
void poly(Document& doc, int layer, const Path& p, double w, bool outline = false) {
    auto body = common();
    body.update(Json{{"layerId",layer},{"netName",""},{"width",mil(w)},
                     {"path",path_json(p,false)},{"polyType",outline?"BOARD_OUTLINE":"NORMAL"}});
    doc.append("POLY",std::move(body));
}
Path mapped(Path input, const Transform& transform) {
    for (auto& p : input) p = transform(p);
    return input;
}
Paths mapped(Paths input, const Transform& transform) {
    for (auto& path : input) path = mapped(std::move(path),transform);
    return input;
}
struct Placement {
    Point position;
    double angle = 0;
    bool bottom = false;
    Point board_mm(Point local) const { return position+rotate(local,-angle); }
    Point library_mil(Point local) const {
        auto p = eda(local);
        if (bottom) p.y = -p.y;
        if (p.y==0) p.y=0;
        return p;
    }
    int library_layer(int layer) const {
        if (!bottom) return layer;
        if (layer>=1 && layer<=8) return (layer%2) ? layer+1 : layer-1;
        return layer;
    }
    double library_angle(double absolute) const {
        const auto a = degrees((absolute-angle)*(bottom ? -1 : 1));
        return std::round(a*1e9)/1e9;
    }
};

class Builder {
    const Node& source;
    const Node& setup;
    const Options options;
    const Json& project_settings;
    Conversion result;
    Document& pcb = result.project.pcb;
    Summary& stats = result.summary;
    std::map<std::string,int,std::less<>> layers{
        {"F.Cu",1},{"B.Cu",2},{"F.SilkS",3},{"B.SilkS",4},{"F.Silkscreen",3},{"B.Silkscreen",4},
        {"F.Mask",5},{"B.Mask",6},{"F.Paste",7},{"B.Paste",8},{"Edge.Cuts",11},
        {"Dwgs.User",13},{"Cmts.User",13},{"User.Drawings",13},{"User.Comments",13},
        {"Eco1.User",13},{"Eco2.User",13},{"User.Eco1",13},{"User.Eco2",13},
        {"F.Fab",13},{"B.Fab",13},{"F.CrtYd",13},{"B.CrtYd",13},{"F.Courtyard",13},
        {"B.Courtyard",13},{"Margin",13},{"F.Adhes",13},{"B.Adhes",13},
        {"F.Adhesive",13},{"B.Adhesive",13}};
    std::vector<int> copper{1};
    std::map<std::string,std::string,std::less<>> net_codes;
    std::set<std::string> nets{""};
    std::vector<Path> edge_paths;
    std::vector<std::tuple<const Node*,int,std::string>> editable_pours;
    struct Library { std::string footprint, device; std::vector<std::vector<std::string>> pads; };
    std::unordered_map<std::string,Library> libraries;
    std::vector<std::pair<std::string,std::string>> expected_bindings;
    std::size_t expected_tracks = 0, expected_vias = 0, expected_fills = 0;
    double clearance = 0.15, edge_clearance = 0.25, min_track = 0.127;
    double min_via = 0.25, min_drill = 0.15, hole_clearance = 0.25;
    constexpr static std::array<const char*,2> mask_keys{"topSolderExpansion","bottomSolderExpansion"};
    constexpr static std::array<const char*,2> paste_keys{"topPasteExpansion","bottomPasteExpansion"};

    void warn(std::string text) { stats.warnings.insert(std::move(text)); }
    int layer(std::string_view name) const {
        if (const auto found = layers.find(name); found!=layers.end()) return found->second;
        if (name.starts_with("User.")) return 13;
        if (name.ends_with(".Cu")) throw std::runtime_error("unknown copper layer " + std::string(name));
        return 0;
    }
    bool copper_layer(int l) const {
        return std::find(copper.begin(),copper.end(),l)!=copper.end();
    }
    std::set<int> layer_set(const Node& node) const {
        std::set<int> out;
        if (node.has("layer")) out.insert(layer(node.value("layer")));
        for (const auto& a : node.get("layers").items) {
            if (a.atom=="*.Cu") out.insert(copper.begin(),copper.end());
            else if (a.atom=="F&B.Cu") out.insert({1,2});
            else if (a.atom=="*.Mask") out.insert({5,6});
            else if (a.atom=="*.Paste") out.insert({7,8});
            else if (a.atom!="layers" && !a.list) out.insert(layer(a.atom));
        }
        out.erase(0);
        return out;
    }
    std::string net(const Node& node) const {
        const auto& code = node.get("net");
        if (code.items.size()>2) return std::string(code.at(2));
        if (node.has("net_name")) return std::string(node.value("net_name"));
        if (const auto n = net_codes.find(code.at(1)); n!=net_codes.end()) return n->second;
        return std::string(code.at(1));
    }
    void collect_nets(const Node& node) {
        if (node.has("net")) nets.insert(net(node));
        for (const auto& child : node.items)
            if (child.list && child.tag()!="net" && child.tag()!="filled_polygon") collect_nets(child);
    }
    void initialize_layers() {
        for (const auto& item : source.get("layers").items) {
            const auto name = item.at(1);
            if (!name.ends_with(".Cu") || name=="F.Cu" || name=="B.Cu") continue;
            if (copper.size()>=33) throw std::runtime_error("too many copper layers");
            const int id = 14+static_cast<int>(copper.size());
            layers[std::string(name)] = id;
            copper.push_back(id);
        }
        copper.push_back(2);
    }
    void physical_layers() {
        const auto stack = setup.get("stackup").all("layer");
        int dielectric = 360, order = 1000;
        const std::map<int,int> outer{{3,1},{7,2},{5,3},{1,1000},{2,9000},{6,10000},{8,10001},{4,10002}};
        const auto add = [&](int l, Json material, double thickness, Json epsilon, Json loss) {
            pcb.key("LAYER_PHYS",Json::array({"LAYER_PHYS",l}),
                {{"material",std::move(material)},{"thickness",mil(thickness)},
                 {"permittivity",std::move(epsilon)},{"lossTangent",std::move(loss)},
                 {"isKeepIsland",true},{"zIndex",outer.contains(l)?outer.at(l):++order}});
        };
        if (!stack.empty()) {
            for (const auto* entry : stack) {
                const auto name = entry->at(1);
                const int l = name.starts_with("dielectric ") ? ++dielectric : layer(name);
                if (!l) continue;
                const auto optional_number = [&](const char* key) -> Json {
                    return entry->has(key) ? Json(entry->number(key)) : Json(nullptr);
                };
                add(l,entry->has("material")?Json(entry->value("material")):Json(nullptr),
                    entry->number("thickness"),optional_number("epsilon_r"),optional_number("loss_tangent"));
            }
            return;
        }
        const auto thickness = source.get("general").number("thickness",1.6);
        const auto coats = static_cast<double>(copper.size());
        for (const int l : {3,7,5}) add(l,nullptr,l==5?0.01:0,nullptr,nullptr);
        for (const int l : copper) {
            add(l,nullptr,0.035,nullptr,nullptr);
            if (l!=2) add(++dielectric,"FR4",std::max(0.05,(thickness-0.02-0.035*coats)/(coats-1)),4.5,0.02);
        }
        for (const int l : {6,8,4}) add(l,nullptr,l==6?0.01:0,nullptr,nullptr);
    }
    std::vector<const Node*> zones() const {
        auto all = source.all("zone");
        for (const auto& item : source.items)
            if (item.tag()=="footprint" || item.tag()=="module")
                for (const auto* zone : item.all("zone")) all.push_back(zone);
        return all;
    }
    static bool teardrop(const Node& z) { return z.get("attr").has("teardrop"); }
    static std::string connection(const Node& z, bool through) {
        const auto style = z.get("connect_pads").at(1);
        if (style=="yes") return "DIRECT";
        if (style=="no") return "NON_CONNECT";
        if (style=="thru_hole_only" && !through) return "DIRECT";
        return "DIVERGENCE";
    }
    void adjust_rule(const Json& id, Json& entry) {
        if (!entry.contains("ruleContext") || !id.is_array() || id.size()<3) return;
        if (entry.value("ruleState","")!="DEFAULT") return;
        auto& rule = entry["ruleContext"];
        if (id[1]=="SAFE") {
            const auto base = rule["safeSpacing"].at(0);
            Json layer_rules = array;
            for (int l : copper) {
                auto item = base;
                item["layerId"] = l;
                double gap = clearance;
                if (options.pour==PourMode::editable) {
                    double minimum = 1e6;
                    for (const auto* z : zones())
                        if (!z->has("keepout") && !teardrop(*z) && layer_set(*z).contains(l))
                            minimum = std::min(minimum,z->get("connect_pads").number("clearance",clearance));
                    if (minimum<1e6) gap = std::max(clearance,minimum);
                }
                auto& matrix = item["content"];
                for (std::size_t row=0;row<matrix.size();++row)
                    for (std::size_t col=0;col<matrix[row].size();++col) {
                        if (row==11 || col==11) matrix[row][col] = mil(edge_clearance);
                        else if (row==8 || col==8 || row==12) matrix[row][col] = mil(hole_clearance);
                        else if (row==7 || col==7) matrix[row][col] = mil(gap);
                        else matrix[row][col] = mil(clearance);
                    }
                layer_rules.push_back(std::move(item));
            }
            rule["safeSpacing"] = std::move(layer_rules);
        } else if (id[1]=="TRACK") {
            auto base = rule["track"]["content"][0];
            rule["track"]["content"] = array;
            for (const auto l : copper) {
                base["layerId"] = l;
                base["stroMin"] = mil(min_track);
                rule["track"]["content"].push_back(base);
            }
        } else if (id[1]=="RADIUS") {
            rule["minRadius"] = mil(min_via/2);
            rule["minInner"] = mil(min_drill/2);
        } else if (id[1]=="OTHER") {
            rule["holeClearance"] = mil(hole_clearance);
        } else if (id[1]=="COPPER" || id[1]=="PLANE") {
            for (const auto key : {"sglPad","mulPad","track"}) {
                if (!rule.contains(key)) continue;
                const bool through = std::string_view(key)=="mulPad";
                auto base = rule[key]["content"][0];
                rule[key]["content"] = array;
                for (const int l : copper) {
                    auto body = base;
                    body["layerId"] = l;
                    for (const auto* z : zones()) {
                        if (z->has("keepout") || teardrop(*z) || !layer_set(*z).contains(l)) continue;
                        if (std::string_view(key)!="track") {
                            body["connType"] = connection(*z,through);
                            body["spoSpac"] = mil(z->get("fill").number("thermal_gap",0.25));
                            body["spoWidth"] = mil(z->get("fill").number("thermal_bridge_width",0.3));
                        }
                        break;
                    }
                    rule[key]["content"].push_back(std::move(body));
                }
            }
        }
    }
    void defaults() {
        const auto settings = project_settings.value("board",object)
                              .value("design_settings",object).value("rules",object);
        clearance = settings.value("min_clearance",clearance);
        edge_clearance = settings.value("min_copper_edge_clearance",edge_clearance);
        min_track = settings.value("min_track_width",min_track);
        min_via = settings.value("min_via_diameter",min_via);
        min_drill = settings.value("min_through_hole_diameter",min_drill);
        hole_clearance = settings.value("min_hole_clearance",hole_clearance);
        if (source.has("net_class")) {
            double smallest = 1e6;
            for (const auto* klass : source.all("net_class"))
                smallest = std::min(smallest,klass->number("clearance",clearance));
            if (!settings.contains("min_clearance")) clearance = smallest;
        }
        if (options.pour==PourMode::editable) {
            const auto classes = project_settings.value("net_settings",object).value("classes",array);
            double smallest = 1e6;
            for (const auto& klass : classes)
                if (klass.contains("clearance") && klass["clearance"].is_number())
                    smallest = std::min(smallest,klass["clearance"].get<double>());
            if (smallest<1e6) clearance = std::max(clearance,smallest);

        }
        for (const std::string_view raw : pcb_defaults) {
            const auto split = raw.find("||");
            const auto head = Json::parse(raw.substr(0,split));
            auto body = Json::parse(raw.substr(split+2,raw.rfind('|')-split-2));
            const auto type = head.at("type").get<std::string>();
            const auto id = head.at("id").get<std::string>();
            if (type=="LAYER") {
                const int l = body.at("layerId");
                const bool active = l==11 || l==12 || l==13 || (l>=1 && l<=8) || copper_layer(l);
                body["use"] = active;
                body["show"] = active && l!=13;
            } else if (type=="RULE") adjust_rule(Json::parse(id),body);
            pcb.add(type,id,std::move(body));
        }
        physical_layers();
        pcb.add("ACTIVE_LAYER","ACTIVE_LAYER",{{"layerId",1}});
    }

    static bool match_net(std::string_view pattern, std::string_view word) {
        std::size_t p=0,w=0,star=pattern.npos,back=0;
        while (w<word.size()) {
            if (p<pattern.size() && (pattern[p]==word[w] || pattern[p]=='?')) { ++p; ++w; }
            else if (p<pattern.size() && pattern[p]=='*') { star=p++; back=w; }
            else if (star!=pattern.npos) { p=star+1; w=++back; }
            else return false;
        }
        while (p<pattern.size() && pattern[p]=='*') ++p;
        return p==pattern.size();
    }
    Json rule_copy(std::string_view type,std::string_view name) const {
        const auto key=Json::array({"RULE",type,name}).dump();
        for (const auto& row : pcb.rows)
            if (row.type=="RULE" && row.id==key) return row.body;
        throw std::runtime_error("Missing embedded design rule");
    }
    void named_rule(std::string_view type,std::string_view name,Json source_rule) {
        source_rule["ruleState"]="NORMAL";
        pcb.key("RULE",Json::array({"RULE",type,name}),std::move(source_rule));
    }
    static void set_spacing(Json& rule,double gap,bool copper_only) {
        for (auto& table : rule["ruleContext"]["safeSpacing"]) {
            auto& matrix=table["content"];
            for (std::size_t row=0;row<matrix.size();++row) {
                for (std::size_t col=0;col<matrix[row].size();++col) {
                    if (row>=11 || col>=11 || row==8 || col==8) continue;
                    if (!copper_only || row==7 || col==7) matrix[row][col]=mil(gap);
                }
            }
        }
    }
    void editable_rules() {
        std::map<std::string,Json,std::less<>> classes;
        const auto net_settings=project_settings.value("net_settings",object);
        auto patterns=net_settings.value("netclass_patterns",array);
        const auto explicit_assignments=net_settings.value("netclass_assignments",object);
        for (const auto& c : net_settings.value("classes",array))
            classes.emplace(c.at("name").get<std::string>(),c);
        for (const auto* c : source.all("net_class")) {
            const std::string name(c->at(1));
            if (!classes.contains(name))
                classes[name]={{"clearance",c->number("clearance",clearance)},
                               {"track_width",c->number("trace_width",min_track)}};
            for (const auto* n : c->all("add_net"))
                patterns.push_back(Json{{"netclass",name},{"pattern",n->at(1)}});
        }
        if (const auto def=classes.find("Default");def!=classes.end()) {
            for (auto& row : pcb.rows) {
                if (row.type!="RULE" || row.body.value("ruleState","")!="DEFAULT") continue;
                const auto type=Json::parse(row.id).at(1);
                auto& context=row.body.at("ruleContext");
                if (type=="TRACK")
                    for (auto& layer : context["track"]["content"])
                        layer["stroDef"]=mil(def->second.value("track_width",min_track));
                if (type=="RADIUS") {
                    context["defRadius"]=mil(def->second.value("via_diameter",0.6)/2);
                    context["defInner"]=mil(def->second.value("via_drill",0.3)/2);
                }
            }
        }
        const auto safe=rule_copy("SAFE","copperThickness1oz");
        const auto track_rule=rule_copy("TRACK","copperThickness1oz");
        const auto via_rule=rule_copy("RADIUS","viaSize");
        const auto thermal=rule_copy("COPPER","copperRegion");
        std::set<std::string> emitted;
        std::map<std::string,Json> net_rules;
        const auto selector = [&](std::string_view type, std::string_view id, Json keys, Json copper_keys) {
            pcb.key("RULE_SELECTOR",Json::array({"RULE_SELECTOR",Json::array({type,id})}),
                    {{"ruleOrder",type=="POUR"?2:4},{"ruleKeyValue",std::move(keys)},
                     {"copperValue",std::move(copper_keys)},{"innerPlaneValue",object},{"parent",nullptr}});
        };
        for (const auto& n : nets) {
            if (n.empty()) continue;
            std::string name="Default";
            int priority=2147483647;
            const auto consider=[&](const std::string& candidate) {
                const auto c=classes.find(candidate);
                if (c==classes.end()) return;
                const int rank=c->second.value("priority",2147483647);
                if (rank<priority || (rank==priority && name=="Default")) {
                    priority=rank;
                    name=candidate;
                }
            };
            if (explicit_assignments.contains(n)) {
                const auto& values=explicit_assignments.at(n);
                if (values.is_string()) consider(values.get<std::string>());
                if (values.is_array())
                    for (const auto& c : values) if (c.is_string()) consider(c.get<std::string>());
            }
            for (const auto& p : patterns)
                if (match_net(p.value("pattern",""),n)) consider(p.value("netclass",""));
            if (name=="Default") continue;
            const auto label="KiCad "+name;
            if (emitted.insert(label).second) {
                const auto& klass=classes.at(name);
                auto clear=safe;
                set_spacing(clear,std::max(clearance,klass.value("clearance",clearance)),false);
                named_rule("SAFE",label,std::move(clear));
                auto traces=track_rule;
                for (auto& layer : traces["ruleContext"]["track"]["content"])
                    layer["stroDef"]=mil(klass.value("track_width",min_track));
                named_rule("TRACK",label,std::move(traces));
                auto vias=via_rule;
                vias["ruleContext"]["defRadius"]=mil(klass.value("via_diameter",0.6)/2);
                vias["ruleContext"]["defInner"]=mil(klass.value("via_drill",0.3)/2);
                named_rule("RADIUS",label,std::move(vias));
            }
            net_rules[n]={{"SAFE",label},{"TRACK",label},{"RADIUS",label}};
        }
        std::map<std::string,Json> net_zones;
        for (const auto& [zone,l,id] : editable_pours) {
            const auto name=net(*zone);
            auto separate=safe;
            const auto gap=zone->get("connect_pads").number("clearance",clearance);
            set_spacing(separate,gap,true);
            const auto rule="KiCad zone "+id;
            named_rule("SAFE",rule,separate);
            auto spokes=thermal;
            for (const auto role : {"sglPad","mulPad"}) {
                for (auto& entry : spokes["ruleContext"][role]["content"]) {
                    entry["connType"]=connection(*zone,std::string_view(role)=="mulPad");
                    entry["spoSpac"]=mil(zone->get("fill").number("thermal_gap",0.25));
                    entry["spoWidth"]=mil(zone->get("fill").number("thermal_bridge_width",0.3));
                }
            }
            named_rule("COPPER",rule,std::move(spokes));
            selector("POUR",id,{{"COPPER",rule}},{{"COPPER",rule}});
            if (!name.empty()) {
                if (!net_zones.contains(name)) net_zones[name]=safe;
                for (auto& entry : net_zones[name]["ruleContext"]["safeSpacing"])
                    if (entry["layerId"]==l)
                        for (const auto& z_entry : separate["ruleContext"]["safeSpacing"])
                            if (z_entry["layerId"]==l) entry=z_entry;
            }
        }
        for (const auto& [n,settings] : net_zones) {
            const auto rule="KiCad pours "+n;
            named_rule("SAFE",rule,settings);
            if (!net_rules.contains(n)) net_rules[n]=object;
            selector("NET",n,net_rules.at(n),{{"COPPER",rule}});
        }
        for (const auto& [n,rules] : net_rules)
            if (!net_zones.contains(n)) selector("NET",n,rules,object);
    }

    void draw(Document& doc, const Node& n, int l, const Transform& tr) {
        if (!l) return;
        auto p = graphic(n);
        if (p.size()<2) return;
        if (l==11) {
            if (n.tag().ends_with("_poly") && p.front()!=p.back()) p.push_back(p.front());
            edge_paths.push_back(mapped(std::move(p),tr));
        } else if (filled(n)) {
            fill(doc,l,{mapped(std::move(p),tr)},net(n));
        } else if (p.size()>100 && &doc!=&pcb) {
            constexpr std::size_t chunk = 80;
            for (std::size_t begin=0; begin+1<p.size(); begin+=chunk-1) {
                const auto end = std::min(p.size(),begin+chunk);
                poly(doc,l,mapped(Path(p.begin()+begin,p.begin()+end),tr),width(n,.15));
            }
        } else {
            if (n.tag().ends_with("_poly") && p.front()!=p.back()) p.push_back(p.front());
            if (l==7 || l==8)
                fill(doc,l,mapped(stroke_geometry(p,width(n,.15)),tr));
            else
                poly(doc,l,mapped(std::move(p),tr),width(n,.15));
        }
    }
    Text read_text(const Node& item, std::string value, Point pos) const {
        const auto& effects = item.get("effects");
        const auto& font = effects.get("font");
        const auto& justify = effects.get("justify");
        const auto size = font.has("size") ? point(font.get("size")) : Point{1,1};
        return {std::move(value),std::string(font.value("face")),pos,size,decimal(item.get("at").at(3)),
                font.number("thickness",size.y/8),font.number("line_spacing",1),
                justify.has("left")?-1:justify.has("right")?1:0,
                justify.has("top")?-1:justify.has("bottom")?1:0,
                justify.has("mirror"),enabled(font,"italic"),enabled(font,"bold"),
                enabled(item,"knockout")};
    }
    void text(const Node& n, std::string value, Point position, int l, bool footprint_text = false) {
        if (!l || value.empty() || enabled(n,"hide") || enabled(n.get("effects"),"hide")) return;
        auto t = read_text(n,std::move(value),position);
        if (footprint_text && !enabled(n,"unlocked")) {
            const auto angle = std::remainder(t.angle,360.0);
            if (angle>90) t.angle -= 180;
            if (angle<-90) t.angle += 180;
        }
        const bool is_silk = l==3 || l==4;
        if (is_silk) ++stats.silk_texts;
        const bool vector = options.silk==SilkMode::vector && is_silk && t.face.empty() && !t.knockout;
        if (options.silk==SilkMode::vector && is_silk && !vector)
            warn("Silkscreen with TrueType or knockout uses native text");
        const auto a = eda(position);
        auto b = common();
        const std::array<std::string,3> h{"LEFT","CENTER","RIGHT"}, v{"TOP","MIDDLE","BOTTOM"};
        b.update(Json{{"layerId",vector?13:l},{"x",a.x},{"y",a.y},{"text",t.value},
                      {"fontFamily",t.face.empty()?"default":t.face},{"fontSize",mil(t.size.y)},
                      {"strokeWidth",mil(t.width)},{"bold",t.bold},{"italic",t.italic},
                      {"angle",degrees(t.angle)},{"origin",h[t.horizontal+1]+"_"+v[t.vertical+1]},
                      {"reverse",t.knockout},{"expansion",t.knockout?mil(t.width/2):0},
                      {"mirror",t.mirror && l!=4},{"specialColor",nullptr}});
        pcb.append("STRING",std::move(b));
        if (!vector) return;
        for (const auto& path : text_strokes(t)) {
            if (path.size()==1) {
                fill(pcb,l,mapped(stroke_geometry(path,t.width),eda));
                continue;
            }
            poly(pcb,l,mapped(path,eda),t.width);
        }
    }
    Paths pad_shape(const Node& pad, Point size, double mask_offset = 0) {
        const auto shape = pad.at(3);
        const double min = std::min(size.x,size.y);
        if (shape=="custom") {
            const bool circle = pad.get("options").value("anchor")!="rect";
            Paths shapes{rounded_rectangle(size,circle?min/2:0)};
            for (const auto& primitive : pad.get("primitives").items) {
                if (!primitive.list) continue;
                auto p = graphic(primitive);
                if (p.empty()) continue;
                if (filled(primitive) || (primitive.tag()=="gr_poly" && !primitive.has("fill"))) {
                    if (primitive.tag()=="gr_poly" && p.front()!=p.back()) p.push_back(p.front());
                    if (signed_area(p)<0) std::reverse(p.begin(),p.end());
                    shapes.push_back(p);
                }
                const auto outline = stroke_geometry(p,width(primitive));
                shapes.insert(shapes.end(),outline.begin(),outline.end());
            }
            return outline_geometry(shapes,mask_offset,true);
        }
        const Point expanded{size.x+2*mask_offset,size.y+2*mask_offset};
        if (shape=="trapezoid") {
            const auto delta = point(pad.get("rect_delta"));
            const auto x = size.x/2, y = size.y/2, dx = delta.x/2, dy = delta.y/2;
            return outline_geometry({{{x+dy,y+dx},{-x-dy,y-dx},
                                      {-x+dy,-y+dx},{x-dy,-y-dx}}},mask_offset);
        }
        if (shape=="chamfered_rect" || pad.has("chamfer")) {
            const auto& c = pad.get("chamfer");
            const double cut = min*pad.number("chamfer_ratio");
            const double radius = min*pad.number("roundrect_rratio");
            Path contour;
            constexpr std::array corners{"bottom_right","bottom_left","top_left","top_right"};
            constexpr std::array<Point,4> sign{{{1,1},{-1,1},{-1,-1},{1,-1}}};
            for (std::size_t i=0;i<sign.size();++i) {
                const auto s = sign[i];
                const Point corner{s.x*size.x/2,s.y*size.y/2};
                const Point prev = sign[(i+3)%4], next = sign[(i+1)%4];
                if (c.has(corners[i])) {
                    contour.push_back(corner+(prev-s)*(cut/2));
                    contour.push_back(corner+(next-s)*(cut/2));
                } else if (radius>0) {
                    const auto center = corner-Point{s.x*radius,s.y*radius};
                    for (int j=0;j<=16;++j)
                        contour.push_back(center+rotate({radius,0},90.0*i+90.0*j/16));
                } else contour.push_back(corner);
            }
            return outline_geometry({contour},mask_offset);
        }
        const double r = shape=="oval" || shape=="circle" ? min/2 :
                         shape=="roundrect" ? min*pad.number("roundrect_rratio") : 0;
        auto p = rounded_rectangle(expanded,r>0?std::max(0.0,r+mask_offset):0);
        return p.empty()?Paths{}:Paths{std::move(p)};
    }
    static Json attribute(std::string parent, std::string key, std::string value) {
        auto body = common();
        body.update(Json{{"layerId",3},{"x",nullptr},{"y",nullptr},{"parentId",std::move(parent)},
                         {"key",std::move(key)},{"value",std::move(value)},{"keyVisible",false},
                         {"valueVisible",false},{"fontFamily","default"},{"fontSize",45},
                         {"strokeWidth",6},{"bold",false},{"italic",false},{"origin","LEFT_BOTTOM"},
                         {"angle",0},{"reverse",false},{"expansion",0},{"mirror",false}});
        return body;
    }
    double setting(const Node& pad, const Node& fp, std::string_view key, double fallback = 0) const {
        return pad.number(key,fp.number(key,setup.number(key,fallback)));
    }
    void window(int layer_id, const Node& pad, Point size, double offset, const Transform& to_board) {
        const auto paths = pad_shape(pad,size,offset);
        if (!paths.empty()) fill(pcb,layer_id,mapped(paths,to_board));
    }
    std::vector<Json> make_pad(const Node& pad, const Node& fp, const Placement& place) {
        const auto ls = layer_set(pad);
        const auto shape = pad.at(3);
        const auto at = point(pad.get("at"));
        const auto abs_angle = decimal(pad.get("at").at(3));
        const auto drill = pad.get("drill");
        const Point size = point(pad.get("size"));
        const auto dindex = drill.at(1)=="oval" ? 2u : 1u;
        const double dx = decimal(drill.at(dindex)), dy = decimal(drill.at(dindex+1),dx);
        const bool hole = dx>0 && dy>0, slot = hole && std::abs(dx-dy)>1e-6;
        const bool turned = slot && dy>dx;
        const bool plated = pad.at(2)!="np_thru_hole";
        const bool has_copper = std::any_of(ls.begin(),ls.end(),[&](int l){return copper_layer(l);});
        const auto center = place.library_mil(at);
        const auto offset = point(drill.get("offset"));
        const auto center_mm = place.board_mm(at);
        const auto to_board = [&](Point p){return eda(center_mm+rotate(p+offset,-abs_angle));};
        const auto mask_offset = setting(pad,fp,"solder_mask_margin",setup.number("pad_to_mask_clearance"));
        const auto paste_offset = setting(pad,fp,"solder_paste_margin",setup.number("pad_to_paste_clearance"));
        const auto paste_ratio = setting(pad,fp,"solder_paste_margin_ratio",setup.number("pad_to_paste_clearance_ratio"));
        const bool polygon = shape=="custom" || shape=="trapezoid" || shape=="chamfered_rect" || pad.has("chamfer");
        const bool single_outer = ls.contains(1)!=ls.contains(2);
        const int outer_side = ls.contains(2) ? 1 : 0;
        const bool native_paste = !hole && !polygon && paste_ratio==0 && single_outer;
        for (int side=0;side<2;++side) {
            const int paste = 7+side, mask = 5+side;
            if (ls.contains(paste) && (!native_paste || side!=outer_side)) {
                window(paste,pad,size*(1+2*paste_ratio),paste_offset,to_board);
                ++stats.stencil_windows;
            }
            if (ls.contains(mask) && (polygon || !plated || !has_copper || (!hole && !ls.contains(1+side))))
                window(mask,pad,size,mask_offset,to_board);
        }
        if (!has_copper && !hole) return {};
        if (size.x<=0 || size.y<=0) throw std::runtime_error("nonpositive pad size");
        const int target_layer = hole || (ls.contains(1) && ls.contains(2)) ? 12 :
                                 ls.contains(1)?place.library_layer(1):ls.contains(2)?place.library_layer(2):
                                 *std::find_if(ls.begin(),ls.end(),[&](int l){return copper_layer(l);});
        const Point dims = turned?Point{size.y,size.x}:size;
        const double angle = degrees(place.library_angle(abs_angle)+(turned?90:0));
        const auto off = place.library_mil(turned?rotate(offset,90):offset);
        auto data = common();
        data.update(Json{{"layerId",target_layer},{"netName",""},{"num",pad.at(1)},
                         {"centerX",center.x},{"centerY",center.y},{"padAngle",angle},
                         {"hole",hole?Json{{"holeType",slot?"SLOT":"ROUND"},{"width",mil(std::max(dx,dy))},
                                           {"height",mil(std::min(dx,dy))}}:Json(nullptr)},
                         {"specialPad",array},{"padOffsetX",off.x},{"padOffsetY",off.y},
                         {"relativeAngle",0},{"plated",plated},{"padType","NORMAL"},
                         {"connectMode",plated?"DIRECT":"NON_CONNECT"},{"spokeSpace",nullptr},
                         {"spokeWidth",nullptr},{"spokeAngle",nullptr},{"padLen",0},
                         {"unusedInnerLayers",array},{"attrsMap",object},{"propagationDelay",0}});
        if (plated && pad.has("zone_connect")) {
            const int conn = static_cast<int>(pad.number("zone_connect"));
            data["connectMode"] = conn==2 ? "DIRECT" : conn==1 || (conn==3 && hole) ? "DIVERGENCE" :
                                  conn==0 ? "NON_CONNECT" : "DIRECT";
        } else if (plated && options.pour==PourMode::editable) {
            for (const auto* z : zones()) {
                if (z->has("keepout") || teardrop(*z) || net(*z)!=net(pad)) continue;
                const auto z_layers = layer_set(*z);
                if (std::none_of(z_layers.begin(),z_layers.end(),[&](int l){return ls.contains(l);})) continue;
                data["connectMode"] = connection(*z,hole);
                data["spokeSpace"] = mil(z->get("fill").number("thermal_gap",0.25));
                data["spokeWidth"] = mil(z->get("fill").number("thermal_bridge_width",0.3));
                break;
            }
        }
        for (int side=0;side<2;++side) {
            const int physical = place.bottom ? 1-side : side;
            data[mask_keys[side]] = ls.contains(5+physical) && plated && !polygon &&
                (hole || ls.contains(1+physical)) ? mil(mask_offset) : disabled;
            data[paste_keys[side]] = native_paste && ls.contains(7+outer_side) ? mil(paste_offset) : disabled;
        }
        if (!polygon) {
            const char* type = shape=="circle"?"ELLIPSE":shape=="oval"?"OVAL":"RECT";
            data["defaultPad"] = {{"padType",type},{"width",plated?mil(dims.x):0},{"height",plated?mil(dims.y):0}};
            if (std::string_view(type)=="RECT") data["defaultPad"]["radius"]=pad.number("roundrect_rratio")*200;
            return {std::move(data)};
        }
        if (hole) throw std::runtime_error("polygon pad with drill cannot be represented safely");
        std::vector<Json> split;
        for (const auto& path : hole_free_geometry(pad_shape(pad,size))) {
            auto part = data;
            part["padAngle"] = 0;
            part["defaultPad"] = {{"padType","POLYGON"},
                {"path",path_json(mapped(path,[&](Point p){
                    // This importer anchors footprint POLYGON paths at the footprint origin.
                    return center+place.library_mil(rotate(p,place.angle-abs_angle));
                }),true)}};
            split.push_back(std::move(part));
        }
        return split;
    }
    void keepout(Document& doc, const Node& zone, Path p, const Placement* place = nullptr) {
        Json flags = array;
        const auto& keep = zone.get("keepout");
        if (keep.value("copperpour")=="not_allowed") flags.push_back("COPPER");
        if (keep.value("tracks")=="not_allowed") flags.push_back("TRACK");
        if (keep.value("vias")=="not_allowed") flags.push_back("VIA");
        if (keep.value("pads")=="not_allowed" || keep.value("footprints")=="not_allowed")
            flags.push_back("COMPONENT");
        if (p.size()<3 || flags.empty()) return;
        for (const int l : layer_set(zone)) {
            auto b = common();
            b.update(Json{{"layerId",place?place->library_layer(l):l},{"width",10},
                          {"prohibitType",flags},{"path",Json::array({path_json(p,true)})},
                          {"name",zone.value("name")},{"regionType","PROHIBIT"}});
            doc.append("REGION",std::move(b));
        }
    }
    std::string field(const Node& fp, std::string_view key) const {
        for (const auto* p : fp.all("property"))
            if (p->at(1)==key) return std::string(p->at(2));
        for (const auto* p : fp.all("fp_text"))
            if ((key=="Reference" && p->at(1)=="reference") ||
                (key=="Value" && p->at(1)=="value")) return std::string(p->at(2));
        return {};
    }

    void footprint(const Node& fp) {
        const auto at = fp.get("at");
        const Placement place{point(at),decimal(at.at(3)),fp.value("layer")=="B.Cu"};
        const auto ref = field(fp,"Reference"), value = field(fp,"Value");
        const std::string title(fp.at(1));
        Document lib{new_id(),{}};
        const auto tr = [&](Point p){return place.library_mil(p);};
        std::vector<std::vector<std::string>> ids;
        auto bbox = std::array<double,4>{0,0,0,0};
        auto extend = [&](Point p, double x, double y) {
            bbox[0]=std::min(bbox[0],p.x-x);
            bbox[1]=std::min(bbox[1],p.y-y);
            bbox[2]=std::max(bbox[2],p.x+x);
            bbox[3]=std::max(bbox[3],p.y+y);
        };
        for (const auto& item : fp.items) {
            const auto tag = item.tag();
            if (tag=="pad") {
                ids.emplace_back();
                for (auto& body : make_pad(item,fp,place)) {
                    const auto id = new_id();
                    ids.back().push_back(id);
                    lib.add("PAD",id,std::move(body));
                }
                const auto size=point(item.get("size"));
                extend(tr(point(item.get("at"))),mil(size.x/2),mil(size.y/2));
            } else if (tag=="fp_text" || (tag=="property" &&
                        (item.at(1)=="Reference" || item.at(1)=="Value"))) {
                auto str = std::string(item.at(2));
                if (str=="$" "{REFERENCE}") str=ref;
                if (str=="$" "{VALUE}") str=value;
                const int l = layer(item.value("layer"));
                if (l==3 || l==4 || (tag=="fp_text" && l==13 && item.value("layer")=="Dwgs.User"))
                    text(item,std::move(str),place.board_mm(point(item.get("at"))),l,true);
            } else if (tag=="zone") {
                if (item.has("keepout"))
                    keepout(lib,item,mapped(points(item.get("polygon").get("pts")),tr),&place);
                else zone(item,[&](Point p){return eda(place.board_mm(p));},eda);
            } else if (tag.starts_with("fp_") && item.has("layer")) {
                const auto l = layer(item.value("layer"));
                if (l==11 || (l>=5 && l<=8) || copper_layer(l)) {
                    draw(pcb,item,l,[&](Point p){return eda(place.board_mm(p));});
                } else if (l==3 || l==4) {
                    draw(lib,item,place.library_layer(l),tr);
                    for (const auto p : graphic(item)) extend(tr(p),0,0);
                }
            }
        }
        Json fingerprint = Json::array({title});
        for (const auto& record : lib.rows) fingerprint.push_back(Json::array({record.type,record.body}));
        for (const auto* pad : fp.all("pad")) {
            const auto ls = layer_set(*pad);
            Json layer_flags = array;
            for (const auto l : ls) layer_flags.push_back(place.library_layer(l));
            std::sort(layer_flags.begin(),layer_flags.end());
            fingerprint.push_back(Json::array({layer_flags,
                setting(*pad,fp,"solder_mask_margin",setup.number("pad_to_mask_clearance")),
                setting(*pad,fp,"solder_paste_margin",setup.number("pad_to_paste_clearance")),
                setting(*pad,fp,"solder_paste_margin_ratio",setup.number("pad_to_paste_clearance_ratio"))}));
        }
        const auto key = fingerprint.dump();
        auto found = libraries.find(key);
        if (found==libraries.end()) {
            const auto device = new_id();
            found = libraries.emplace(key,Library{lib.id,device,std::move(ids)}).first;
            lib.rows.insert(lib.rows.begin(),{
                {"META","META",{{"title",title},{"description",""},{"tags",array},{"source",""}}},
                {"CANVAS","CANVAS",{{"originX",0},{"originY",0}}},
                {"PART","pid"+new_id(),{{"title",""},{"BBOX",bbox}}}});
            lib.append("ATTR",attribute("","Footprint",title));
            lib.append("ATTR",attribute("","Designator","U?"));
            Document dev{device,{}};
            dev.add("META","META",{{"title",title},{"description",""},{"tags",array},{"source",""},
                                  {"images",array},{"attributes",{{"Symbol",""},{"Footprint",lib.id}}}});
            result.project.libraries.emplace_back("FOOTPRINT",std::move(lib));
            result.project.libraries.emplace_back("DEVICE",std::move(dev));
            ++stats.footprints;
        }
        const auto& definition = found->second;
        const auto cid = new_id();
        Json pin_swap_info = object;
        for (const auto& group : definition.pads)
            for (const auto& id : group) pin_swap_info[cid+id]={{"pinClass",""},{"differentialPairClass",""}};
        const auto p = eda(place.position);
        const auto dev = Json{{"uuid",definition.device},{"name",title},{"source",""}}.dump();
        auto body = common(enabled(fp,"locked"));
        body.update(Json{{"layerId",place.bottom?2:1},{"x",p.x},{"y",p.y},{"angle",degrees(place.angle)},
            {"attrs",{{"Reuse Block",""},{"Group ID",""},{"Channel ID",""},{"Unique ID",ref},{"DeviceName",dev}}},
            {"pinSwap",false},{"footprintPrimitives",true},{"pinSwapInfo",pin_swap_info}});
        pcb.add("COMPONENT",cid,std::move(body));
        pcb.append("ATTR",attribute(cid,"Footprint",definition.footprint));
        pcb.append("ATTR",attribute(cid,"Designator",ref));
        pcb.append("ATTR",attribute(cid,"Value",value));
        ++stats.components;
        std::size_t i=0;
        for (const auto* pad : fp.all("pad")) {
            const auto& physical = definition.pads.at(i++);
            const auto name = net(*pad);
            if (name.empty()) continue;
            if (physical.empty()) throw std::runtime_error("no copper pad for "+ref+"."+std::string(pad->at(1)));
            ++stats.bindings;
            for (const auto& id : physical) {
                auto key_id = Json::array({"PAD_NET",cid,pad->at(1),id});
                expected_bindings.emplace_back(key_id.dump(),name);
                pcb.key("PAD_NET",key_id,{{"partitionId",""},{"padNet",name},{"padLen",nullptr},
                                        {"propagationDelay",nullptr},{"attrsMap",object}});
            }
        }
    }
    void track(const Node& n) {
        const auto l = layer(n.value("layer"));
        if (!copper_layer(l) || n.number("width")<=0) throw std::runtime_error("invalid track");
        const auto p = graphic(n);
        if (p.size()<2) throw std::runtime_error("track without endpoints");
        expected_tracks += p.size()-1;
        for (std::size_t i=1;i<p.size();++i)
            line(pcb,l,eda(p[i-1]),eda(p[i]),n.number("width"),net(n),enabled(n,"locked"));
        if (p.size()==2 && length(p[1]-p[0])<0.01) {
            // Some editor exporters collapse micron-length tracks. Preserve their aperture.
            fill(pcb,l,mapped(stroke_geometry(p,n.number("width")),eda),net(n));
        }
        ++stats.tracks;
    }
    void via(const Node& n) {
        const auto p = eda(point(n.get("at")));
        const double dia=n.number("size"), drill=n.number("drill");
        if (dia<drill || drill<=0) throw std::runtime_error("invalid via diameter");
        auto body = common(enabled(n,"locked"));
        body.update(Json{{"netName",net(n)},{"ruleName",""},{"centerX",p.x},{"centerY",p.y},
                         {"viaDiameter",mil(dia)},{"holeDiameter",mil(drill)},
                         {"viaType","NORMAL"},{"unusedInnerLayers",array}});
        const auto ls = layer_set(n);
        if (ls.size()==2 && (!ls.contains(1) || !ls.contains(2))) {
            std::vector<int> span;
            for (int l : copper) if (ls.contains(l)) span.push_back(l);
            if (span.size()!=2) throw std::runtime_error("invalid blind-via layer pair");
            body["viaType"]="BLIND";
            body["startLayerId"]=span.front();
            body["endLayerId"]=span.back();
            warn("Blind/buried via layer mapping requires EDA verification");
        }
        for (int side=0;side<2;++side) {
            const auto face=side==0?"front":"back";
            const auto setting = n.get("tenting").value(face,setup.get("tenting").value(face,"yes"));
            body[mask_keys[side]] = setting=="no" && !enabled(n,"tent") ? 0 : disabled;
        }
        pcb.append("VIA",std::move(body));
        ++stats.vias;
        ++expected_vias;
    }
    void zone(const Node& z, const Transform& outer, const Transform& filled_transform) {
        if (z.has("keepout")) {
            keepout(pcb,z,mapped(points(z.get("polygon").get("pts")),outer));
            return;
        }
        const auto net_name = net(z);
        const bool fixed = options.pour==PourMode::exact || teardrop(z);
        bool had_copper = false, has_fill = false;
        const auto ls = layer_set(z);
        for (const auto l : ls) if (copper_layer(l)) had_copper = true;
        if (fixed) {
            for (const auto* filled_poly : z.all("filled_polygon")) {
                const int l = filled_poly->has("layer") ? layer(filled_poly->value("layer")) :
                              ls.empty()?0:*ls.begin();
                auto p = points(filled_poly->get("pts"));
                if (!l || p.size()<3) throw std::runtime_error("invalid cached copper polygon");
                fill(pcb,l,{mapped(std::move(p),filled_transform)},net_name,true);
                if (copper_layer(l)) {
                    ++stats.fills;
                    ++expected_fills;
                }
                has_fill = true;
            }
            if (had_copper && !has_fill) warn("Copper zone has no cached fill; refill in KiCad or use --mode editable");
        } else {
            Json paths = array;
            for (const auto* n : z.all("polygon")) {
                auto p = points(n->get("pts"));
                if (p.size()>=3) paths.push_back(path_json(mapped(std::move(p),outer),true));
            }
            if (paths.empty()) throw std::runtime_error("zone without outline");
            for (const int l : ls) {
                if (!copper_layer(l)) continue;
                auto body = common();
                const auto region_name = z.value("name");
                body.update(Json{{"layerId",l},{"netName",net_name},{"width",mil(z.number("min_thickness",.2))},
                    {"name",region_name.empty()?"Pour "+std::to_string(stats.zones+1):std::string(region_name)},
                    {"order",z.number("priority")},{"path",paths},
                    {"pourType",{{"pourType",z.get("fill").value("mode")=="hatch"?"GRID":"SOLID"},{"fineness",0}}},
                    {"keepIsland",z.get("fill").number("island_removal_mode")==1}});
                auto id=new_id();
                pcb.add("POUR",id,std::move(body));
                editable_pours.emplace_back(&z,l,std::move(id));
            }
        }
        if (had_copper) ++stats.zones;
    }
    void outline() {
        constexpr double close = 0.002 * 5000.0/127;
        if (edge_paths.empty()) {
            warn("PCB has no Edge.Cuts");
            return;
        }
        while (!edge_paths.empty()) {
            auto p = std::move(edge_paths.back());
            edge_paths.pop_back();
            while (length(p.front()-p.back())>close) {
                bool joined=false;
                for (auto it=edge_paths.begin();it!=edge_paths.end();++it) {
                    if (length(p.back()-it->back())<=close) std::reverse(it->begin(),it->end());
                    if (length(p.back()-it->front())>close) continue;
                    p.insert(p.end(),it->begin()+1,it->end());
                    edge_paths.erase(it);
                    joined=true;
                    break;
                }
                if (!joined) throw std::runtime_error("open or disconnected Edge.Cuts contour");
            }
            if (p.size()<4) throw std::runtime_error("collapsed Edge.Cuts contour");
            p.back()=p.front();
            poly(pcb,11,p,0.254,true);
            ++stats.outlines;
        }
    }
    void check() {
        std::unordered_map<std::string,std::unordered_set<std::string>> pad_ids;
        std::unordered_map<std::string,std::string> device_footprints;
        for (const auto& [type,doc] : result.project.libraries) {
            if (type=="FOOTPRINT") {
                auto& ids = pad_ids[doc.id];
                for (const auto& r : doc.rows) if (r.type=="PAD") ids.insert(r.id);
            } else if (type=="DEVICE") device_footprints[doc.id]=doc.rows.front().body["attributes"]["Footprint"];
        }
        std::unordered_map<std::string,std::string> instances;
        std::map<std::string,std::string> bindings;
        std::size_t lines=0,vias=0,fills=0,edges=0;
        for (const auto& r : pcb.rows) {
            if (r.body.contains("netName") && !nets.contains(r.body.at("netName").get<std::string>()))
                throw std::runtime_error("record references an unknown net");
            if (r.type=="COMPONENT") {
                const auto dev = Json::parse(r.body["attrs"]["DeviceName"].get<std::string>());
                instances.emplace(r.id,device_footprints.at(dev["uuid"].get<std::string>()));
            } else if (r.type=="PAD_NET") {
                const auto id=Json::parse(r.id);
                if (!pad_ids.at(instances.at(id.at(1).get<std::string>())).contains(id.at(3).get<std::string>()))
                    throw std::runtime_error("PAD_NET references an unknown physical pad");
                const auto n = r.body.at("padNet").get<std::string>();
                if (!nets.contains(n) || !bindings.emplace(r.id,n).second)
                    throw std::runtime_error("invalid or duplicate PAD_NET record");
            } else if (r.type=="LINE" && copper_layer(r.body["layerId"])) ++lines;
            else if (r.type=="VIA") ++vias;
            else if (r.type=="FILL" && r.body["locked"]==true && copper_layer(r.body["layerId"])) ++fills;
            else if (r.type=="POLY" && r.body["polyType"]=="BOARD_OUTLINE") {
                const auto& p=r.body["path"];
                if (p[0]!=p[p.size()-2] || p[1]!=p[p.size()-1])
                    throw std::runtime_error("emitted PCB outline did not close");
                ++edges;
            }
        }
        if (instances.size()!=stats.components || lines!=expected_tracks || vias!=expected_vias ||
            fills!=expected_fills || edges!=stats.outlines || bindings.size()!=expected_bindings.size())
            throw std::runtime_error("offline record-count reconciliation failed");
        for (const auto& [id,n] : expected_bindings)
            if (bindings.at(id)!=n) throw std::runtime_error("offline pad-net reconciliation failed");
    }
public:
    Builder(const Node& root,std::string title,Options opt,const Json& settings)
        : source(root),setup(root.get("setup")),options(opt),project_settings(settings),
          result{Project(std::move(title)),{}} {}
    Conversion run() {
        if (source.tag()!="kicad_pcb") throw std::runtime_error("expected (kicad_pcb ...)");
        stats.version=static_cast<int>(source.number("version"));
        if (stats.version==0) throw std::runtime_error("missing KiCad board version");
        if (stats.version>20260206) warn("KiCad file version is newer than the tested grammar");
        initialize_layers();
        for (const auto* n : source.all("net")) net_codes[std::string(n->at(1))] = n->at(2);
        collect_nets(source);
        defaults();
        for (const auto& n : nets)
            pcb.key("NET",Json::array({"NET",n}),{{"netType",nullptr},{"specialColor",nullptr},
                {"retLine",true},{"differentialName",nullptr},{"isPositiveNet",false},
                {"equalLengthGroupName",nullptr}});
        for (const auto& item : source.items) {
            const auto tag = item.tag();
            if (tag=="footprint" || tag=="module") footprint(item);
            else if (tag=="segment" || tag=="arc") track(item);
            else if (tag=="via") via(item);
            else if (tag=="zone") zone(item,eda,eda);
            else if (tag=="gr_text") text(item,std::string(item.at(1)),point(item.get("at")),layer(item.value("layer")));
            else if (tag=="gr_text_box" || tag=="dimension" || tag=="image" || tag=="gr_bitmap" ||
                     tag=="table" || tag=="gr_barcode")
                warn("Unsupported drawing object: "+std::string(tag));
            else if (tag.starts_with("gr_") && item.has("layer")) draw(pcb,item,layer(item.value("layer")),eda);
        }
        if (options.pour==PourMode::editable) editable_rules();
        outline();
        check();
        return std::move(result);
    }
};
}
Conversion convert(const Node& board,std::string title,Options options,const Json& settings) {
    return Builder(board,std::move(title),options,settings).run();
}
} // namespace k2e
