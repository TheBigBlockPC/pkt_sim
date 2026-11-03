#include "pkt_project.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <limits>

namespace pkt {
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(std::string("Invalid PTRE project: ")+why);}
std::string quote(const std::string& text) {
    const char hex[]="0123456789abcdef";std::string out="\"";
    for(unsigned char c:text) {
        if(c=='"' || c=='\\'){out+='\\';out+=char(c);}
        else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}
        else out+=char(c);
    }
    return out+'"';
}
// Small JSON validator for metadata. Keep raw top-level values so future
// metadata survives a save without interpreting it as application behavior.
class Metadata {
    const std::string& text;size_t pos=0;
    void space(){while(pos<text.size() && (text[pos]==' ' || text[pos]=='\t' || text[pos]=='\r' || text[pos]=='\n'))++pos;}
    bool take(char c){space();if(pos<text.size() && text[pos]==c){++pos;return true;}return false;}
    void expect(char c){require(take(c),"malformed manifest JSON");}
    unsigned hex4() {
        unsigned v=0;
        for(int i=0;i<4;++i){require(pos<text.size(),"truncated JSON escape");unsigned char c=text[pos++];
            require(std::isxdigit(c),"invalid JSON escape");v=(v<<4)+(c<='9'?c-'0':std::tolower(c)-'a'+10);}
        return v;
    }
    void value(int depth) {
        require(depth<64,"manifest nesting limit");space();require(pos<text.size(),"truncated JSON value");
        if(text[pos]=='"'){string();return;}
        if(take('{')){if(take('}'))return;do{string();expect(':');value(depth+1);}while(take(','));expect('}');return;}
        if(take('[')){if(take(']'))return;do{value(depth+1);}while(take(','));expect(']');return;}
        for(const char* literal:{"true","false","null"})if(text.compare(pos,std::char_traits<char>::length(literal),literal)==0){pos+=std::char_traits<char>::length(literal);return;}
        take('-');require(pos<text.size() && text[pos]>='0' && text[pos]<='9',"invalid JSON number");
        if(text[pos++]!='0')while(pos<text.size() && text[pos]>='0' && text[pos]<='9')++pos;
        auto digits=[&]{size_t start=pos;while(pos<text.size() && text[pos]>='0' && text[pos]<='9')++pos;require(pos>start,"invalid JSON number");};
        if(pos<text.size() && text[pos]=='.'){++pos;digits();}
        if(pos<text.size() && (text[pos]=='e' || text[pos]=='E')){++pos;if(pos<text.size() && (text[pos]=='+' || text[pos]=='-'))++pos;digits();}
    }
public:
    explicit Metadata(const std::string& t):text(t){require(t.size()<=1024*1024,"manifest exceeds 1 MiB");}
    std::string string() {
        expect('"');std::string out;
        while(pos<text.size()) {
            unsigned char c=text[pos++];if(c=='"')return out;require(c>=32,"control byte in JSON string");
            if(c!='\\'){out+=char(c);continue;}
            require(pos<text.size(),"truncated JSON escape");c=text[pos++];
            if(c=='"' || c=='\\' || c=='/')out+=char(c);
            else if(c=='b')out+='\b';else if(c=='f')out+='\f';else if(c=='n')out+='\n';else if(c=='r')out+='\r';else if(c=='t')out+='\t';
            else {
                require(c=='u',"invalid JSON escape");unsigned v=hex4();
                if(v>=0xd800 && v<=0xdbff){require(pos+2<=text.size() && text.compare(pos,2,"\\u")==0,"missing JSON surrogate");pos+=2;unsigned low=hex4();require(low>=0xdc00 && low<=0xdfff,"invalid JSON surrogate");v=0x10000+((v-0xd800)<<10)+(low-0xdc00);}
                else require(v<0xdc00 || v>0xdfff,"invalid JSON surrogate");
                if(v<0x80)out+=char(v);
                else {if(v<0x800)out+=char(0xc0|(v>>6));else {if(v<0x10000)out+=char(0xe0|(v>>12));else {out+=char(0xf0|(v>>18));out+=char(0x80|((v>>12)&63));}out+=char(0x80|((v>>6)&63));}out+=char(0x80|(v&63));}
            }
        }
        throw std::runtime_error("Invalid PTRE project: unterminated JSON string");
    }
    ProjectFiles object() {
        ProjectFiles fields;expect('{');
        if(!take('}')){do{auto key=string();expect(':');space();size_t begin=pos;value(0);require(fields.emplace(key,text.substr(begin,pos-begin)).second,"duplicate manifest key");}while(take(','));expect('}');}
        space();require(pos==text.size(),"trailing manifest data");return fields;
    }
};
ProjectFiles metadata(const ProjectFiles& files) {
    auto it=files.find("manifest.json");require(it!=files.end(),"missing manifest.json");
    auto fields=Metadata(it->second).object();
    require(fields.count("format") && Metadata(fields.at("format")).string()=="ptre","unsupported manifest format");
    require(fields.count("version") && fields.at("version")=="1","unsupported manifest version");
    require(fields.count("network") && Metadata(fields.at("network")).string()=="network.netsim","unsupported network entry");
    return fields;
}
std::string manifest(ProjectFiles fields,const std::string& name) {
    fields["format"]=quote("ptre");fields["version"]="1";fields["network"]=quote("network.netsim");fields["name"]=quote(name);
    std::string out="{\n";bool first=true;
    for(const auto& field:fields){if(!first)out+=",\n";first=false;out+="  "+quote(field.first)+": "+field.second;}
    return out+"\n}\n";
}
bool asset(const std::string& path){return path.rfind("assets/",0)==0 && path.back()!='/';}
std::string normalized(std::string path){std::replace(path.begin(),path.end(),'\\','/');return path;}
}
Document decode_ptre(const std::string& bytes,std::string* name,ProjectFiles* retained) {
    auto files=decode_zip(bytes,std::numeric_limits<size_t>::max());metadata(files);
    auto network=files.find("network.netsim");require(network!=files.end(),"missing network.netsim");
    std::string title;auto document=decode_project(network->second,&title);
    for(auto& s:document.snapshots) {
        for(auto& image:s.images)if(image.bytes.empty() && asset(image.path)) {
            auto it=files.find(image.path);require(it!=files.end(),"missing packaged image");image.bytes.assign(it->second.begin(),it->second.end());
        }
        // Also support ordinary .netsim references to archive assets without
        // an explicit image-bank record. No filesystem extraction is needed.
        auto reference=[&](const std::string& path){
            if(!asset(path))return;
            auto it=files.find(path);require(it!=files.end(),"missing referenced asset");
            if(std::none_of(s.images.begin(),s.images.end(),[&](const EmbeddedImage& im){return im.path==path;}))s.images.push_back({path,{it->second.begin(),it->second.end()}});
        };
        reference(s.logical_background);for(auto& c:s.clusters)reference(c.background);
        for(auto& n:s.physical.nodes)reference(n.background);
        for(auto& d:s.devices){reference(d.logical_icon);reference(d.physical_icon);}
    }
    // Only ancillary entries need to survive editing; generated core entries
    // are rebuilt on save. Keep the manifest to preserve unknown metadata.
    files.erase("network.netsim");
    if(name)*name=title;
    if(retained)*retained=std::move(files);
    return document;
}
std::string encode_ptre(const Document& document,const std::string& name,const ProjectFiles& retained) {
    ProjectFiles files=retained,fields;
    if(files.count("manifest.json"))fields=metadata(files);
    files["assets/"];files["assets/images/"];files["assets/icons/"];files["assets/backgrounds/"];files["machines/"];files["extensions/"];
    Document portable=document;size_t counter=0;
    for(auto& s:portable.snapshots) {
        std::map<std::string,std::string> paths;
        auto store=[&](const std::vector<uint8_t>& data,const std::string& category,const std::string& previous){
            std::string content(data.begin(),data.end()),path;
            if(asset(previous) && (!files.count(previous) || files.at(previous)==content))path=previous;
            else {
                std::string ext=data.size()>=4 && data[0]==0x89 && data[1]=='P' && data[2]=='N' && data[3]=='G'?".png":data.size()>=2 && data[0]==0xff && data[1]==0xd8?".jpg":".bin";
                do{path="assets/"+category+"/image-"+std::to_string(++counter)+ext;}while(files.count(path));
            }
            files[path]=std::move(content);return path;
        };
        for(auto& image:s.images) {
            if(image.bytes.empty())continue;
            std::string category="images";
            if(s.logical_background==image.path || std::any_of(s.clusters.begin(),s.clusters.end(),[&](const LogicalCluster& c){return c.background==image.path;}) || std::any_of(s.physical.nodes.begin(),s.physical.nodes.end(),[&](const PhysicalNode& n){return n.background==image.path;}))category="backgrounds";
            else if(std::any_of(s.devices.begin(),s.devices.end(),[&](const Device& d){return d.logical_icon==image.path || d.physical_icon==image.path;}))category="icons";
            auto path=store(image.bytes,category,image.path);
            if(!image.path.empty())paths.emplace(normalized(image.path),path);
            image.path=path;image.bytes.clear();
        }
        auto rewrite=[&](std::string& path){auto it=paths.find(normalized(path));if(it!=paths.end())path=it->second;};
        rewrite(s.logical_background);for(auto& c:s.clusters)rewrite(c.background);
        for(auto& n:s.physical.nodes)rewrite(n.background);
        for(auto& d:s.devices){rewrite(d.logical_icon);rewrite(d.physical_icon);}
        auto background=[&](std::string& path,std::vector<uint8_t>& data){if(data.empty())return;path=store(data,"backgrounds",path);data.clear();s.images.push_back({path,{}});};
        background(s.logical_background,s.logical_background_bytes);for(auto& c:s.clusters)background(c.background,c.background_bytes);
    }
    files["manifest.json"]=manifest(std::move(fields),name);
    require(files.at("manifest.json").size()<=1024*1024,"manifest exceeds 1 MiB");
    files["network.netsim"]=encode_project(portable,name);
    return encode_zip(files,std::numeric_limits<size_t>::max());
}
}
