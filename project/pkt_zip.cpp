#include "pkt_zip.h"
#include <zlib.h>
#include <algorithm>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <vector>

namespace pkt {
namespace {
constexpr size_t limit=512ull*1024*1024;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(std::string("Invalid PTRE ZIP: ")+why);}
uint32_t get(const std::string& s,size_t p,size_t n) {
    require(p<=s.size() && n<=s.size()-p,"truncated record");
    uint32_t v=0;for(size_t i=0;i<n;++i)v|=uint32_t(uint8_t(s[p+i]))<<(8*i);return v;
}
void put(std::string& s,uint32_t v,size_t n){for(size_t i=0;i<n;++i)s+=char(v>>(8*i));}
void path_ok(const std::string& name) {
    require(!name.empty() && name.size()<=65535 && name.front()!='/',"invalid entry path");
    require(name.find_first_of("\\:") == std::string::npos && name.find('\0')==std::string::npos,"unsafe entry path");
    size_t p=0;
    while(p<name.size()) {
        size_t end=name.find('/',p);if(end==std::string::npos)end=name.size();
        auto part=name.substr(p,end-p);require(!part.empty() && part!="." && part!="..","unsafe entry path");p=end+1;
    }
}
std::string deflate_raw(const std::string& input) {
    z_stream z{};require(deflateInit2(&z,Z_DEFAULT_COMPRESSION,Z_DEFLATED,-MAX_WBITS,8,Z_DEFAULT_STRATEGY)==Z_OK,"cannot initialize compressor");
    std::string out;
    try{out.resize(deflateBound(&z,input.size()));}catch(...){deflateEnd(&z);throw;}
    z.next_in=reinterpret_cast<Bytef*>(const_cast<char*>(input.data()));z.avail_in=uInt(input.size());
    z.next_out=reinterpret_cast<Bytef*>(out.data());z.avail_out=uInt(out.size());
    int rc=deflate(&z,Z_FINISH);size_t n=z.total_out;deflateEnd(&z);
    require(rc==Z_STREAM_END,"compression failed");out.resize(n);return out;
}
std::string inflate_raw(const std::string& bytes,size_t offset,size_t packed,size_t size) {
    std::string out(size+1,'\0');z_stream z{};
    require(inflateInit2(&z,-MAX_WBITS)==Z_OK,"cannot initialize decompressor");
    z.next_in=reinterpret_cast<Bytef*>(const_cast<char*>(bytes.data()+offset));z.avail_in=uInt(packed);
    z.next_out=reinterpret_cast<Bytef*>(out.data());z.avail_out=uInt(out.size());
    int rc=inflate(&z,Z_FINISH);bool ok=rc==Z_STREAM_END && z.total_in==packed && z.total_out==size;
    inflateEnd(&z);require(ok,"invalid deflate stream or expanded size");out.resize(size);return out;
}
}
ProjectFiles decode_zip(const std::string& bytes,size_t max_bytes) {
    const size_t limit=std::min<size_t>(max_bytes,512ull*1024*1024ull);
    require(bytes.size()>=22 && bytes.size()<=limit,"file size limit or missing end record");
    size_t end=bytes.size()-22;
    for(;;) {
        if(get(bytes,end,4)==0x06054b50 && end+22+get(bytes,end+20,2)==bytes.size())break;
        require(end>0 && bytes.size()-end<65557,"missing end record");--end;
    }
    require(get(bytes,end+4,2)==0 && get(bytes,end+6,2)==0,"multi-disk archives are unsupported");
    size_t count=get(bytes,end+10,2),central=get(bytes,end+16,4),central_size=get(bytes,end+12,4);
    require(count<=10000 && count==get(bytes,end+8,2),"entry count limit or ZIP64");
    require(central<=end && central_size==end-central,"invalid central directory or ZIP64");
    ProjectFiles result;size_t pos=central,total=0;std::set<std::string> paths;
    std::vector<std::pair<size_t,size_t>> spans;
    for(size_t i=0;i<count;++i) {
        require(pos<=end && end-pos>=46 && get(bytes,pos,4)==0x02014b50,"invalid central entry");
        unsigned flags=get(bytes,pos+8,2),method=get(bytes,pos+10,2);
        size_t packed=get(bytes,pos+20,4),size=get(bytes,pos+24,4),names=get(bytes,pos+28,2);
        size_t record=46+names+get(bytes,pos+30,2)+get(bytes,pos+32,2),local=get(bytes,pos+42,4);
        require(record<=end-pos && get(bytes,pos+34,2)==0,"truncated or multi-disk entry");
        require((flags & ~0x080e)==0 && (method==0 || method==8),"encrypted or unsupported entry");
        std::string name=bytes.substr(pos+46,names);path_ok(name);
        auto key=name.back()=='/'?name.substr(0,name.size()-1):name;
        require(paths.insert(key).second,"duplicate entry path");
        unsigned type=(get(bytes,pos+38,4)>>16)&0170000;
        require(type==0 || type==0100000 || (type==0040000 && name.back()=='/'),"symlink or special entry");
        require(size<=limit-total && packed<=limit,"expanded size limit");total+=size;
        require(local<=central && central-local>=30 && get(bytes,local,4)==0x04034b50,"invalid local header");
        require(get(bytes,local+6,2)==flags && get(bytes,local+8,2)==method,"local/central method mismatch");
        size_t local_names=get(bytes,local+26,2),header=30+local_names+get(bytes,local+28,2);
        require(header<=central-local && bytes.substr(local+30,local_names)==name,"local/central path mismatch");
        size_t data=local+header;require(packed<=central-data,"truncated entry data");
        uint32_t crc=get(bytes,pos+16,4);
        if(!(flags&8))require(get(bytes,local+14,4)==crc && get(bytes,local+18,4)==packed && get(bytes,local+22,4)==size,"local/central size or CRC mismatch");
        spans.push_back({local,data+packed});
        std::string content;
        if(method==0){require(packed==size,"invalid stored size");content=bytes.substr(data,size);}
        else content=inflate_raw(bytes,data,packed,size);
        require(crc32(0,reinterpret_cast<const Bytef*>(content.data()),uInt(content.size()))==crc,"CRC mismatch");
        require(name.back()!='/' || content.empty(),"nonempty directory");
        result.emplace(std::move(name),std::move(content));pos+=record;
    }
    require(pos==end,"unexpected central directory data");
    std::sort(spans.begin(),spans.end());
    for(size_t i=1;i<spans.size();++i)require(spans[i].first>=spans[i-1].second,"overlapping entries");
    return result;
}
std::string encode_zip(const ProjectFiles& files) {
    require(files.size()<=10000,"entry count limit");
    std::string bytes,central;size_t total=0;std::set<std::string> paths;
    for(const auto& file:files) {
        const auto& name=file.first;const auto& data=file.second;path_ok(name);
        require(paths.insert(name.back()=='/'?name.substr(0,name.size()-1):name).second,"duplicate entry path");
        require(data.size()<=limit-total,"expanded size limit");total+=data.size();
        require(name.back()!='/' || data.empty(),"nonempty directory");
        auto packed=deflate_raw(data);unsigned method=8;
        if(packed.size()>=data.size()){packed=data;method=0;}
        require(bytes.size()+packed.size()+name.size()+30<=limit,"file size limit");
        uint32_t offset=uint32_t(bytes.size()),crc=crc32(0,reinterpret_cast<const Bytef*>(data.data()),uInt(data.size()));
        put(bytes,0x04034b50,4);put(bytes,20,2);put(bytes,0x800,2);put(bytes,method,2);
        put(bytes,0,2);put(bytes,0x21,2);put(bytes,crc,4);put(bytes,uint32_t(packed.size()),4);put(bytes,uint32_t(data.size()),4);
        put(bytes,uint32_t(name.size()),2);put(bytes,0,2);bytes+=name;bytes+=packed;
        put(central,0x02014b50,4);put(central,20,2);put(central,20,2);put(central,0x800,2);put(central,method,2);
        put(central,0,2);put(central,0x21,2);put(central,crc,4);put(central,uint32_t(packed.size()),4);put(central,uint32_t(data.size()),4);
        put(central,uint32_t(name.size()),2);put(central,0,2);put(central,0,2);put(central,0,2);put(central,0,2);
        put(central,name.back()=='/'?16:0,4);put(central,offset,4);central+=name;
    }
    require(bytes.size()+central.size()+22<=limit,"file size limit");
    uint32_t offset=uint32_t(bytes.size());bytes+=central;
    put(bytes,0x06054b50,4);put(bytes,0,2);put(bytes,0,2);put(bytes,uint32_t(files.size()),2);put(bytes,uint32_t(files.size()),2);
    put(bytes,uint32_t(central.size()),4);put(bytes,offset,4);put(bytes,0,2);return bytes;
}
}
