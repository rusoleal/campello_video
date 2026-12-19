#include "movie.hpp"

#include <algorithm>
#include <fstream>
#include <limits>

namespace systems::leal::campello_video::quicktime {

namespace {

constexpr std::uint32_t VIDEO_TRACK = 1;
constexpr std::uint32_t TIMECODE_TRACK = 2;

void matrix(Bytes& b) {
    for (const std::uint32_t v : {0x00010000u, 0u, 0u, 0u, 0x00010000u, 0u, 0u, 0u, 0x40000000u}) b.u32(v);
}

std::uint64_t duration(const Movie& m) { return std::uint64_t{m.sampleDuration} * m.sizes.size(); }

std::uint32_t clamp32(std::uint64_t v) {
    return v > std::numeric_limits<std::uint32_t>::max() ? std::numeric_limits<std::uint32_t>::max()
                                                         : static_cast<std::uint32_t>(v);
}

void movieHeader(Bytes& b, const Movie& m, std::uint32_t nextTrack) {
    const auto at = b.begin("mvhd");
    b.u32(0);  // version, flags
    b.u32(0);  // created
    b.u32(0);  // modified
    b.u32(m.timescale);
    b.u32(clamp32(duration(m)));
    b.u32(0x00010000);  // rate 1.0
    b.u16(0x0100);      // volume 1.0
    b.zeros(10);
    matrix(b);
    b.zeros(24);  // preview, poster, selection, current time
    b.u32(nextTrack);
    b.end(at);
}

void trackHeader(Bytes& b, const Movie& m, std::uint32_t id, std::uint32_t width, std::uint32_t height) {
    const auto at = b.begin("tkhd");
    b.u32(0x00000003);  // enabled, in the movie
    b.u32(0);
    b.u32(0);
    b.u32(id);
    b.u32(0);
    b.u32(clamp32(duration(m)));
    b.zeros(8);
    b.u16(0);  // layer
    b.u16(0);  // alternate group
    b.u16(0);  // volume
    b.u16(0);
    matrix(b);
    b.u32(width << 16);
    b.u32(height << 16);
    b.end(at);
}

void mediaHeader(Bytes& b, const Movie& m) {
    const auto at = b.begin("mdhd");
    b.u32(0);
    b.u32(0);
    b.u32(0);
    b.u32(m.timescale);
    b.u32(clamp32(duration(m)));
    b.u16(0);  // English
    b.u16(0);  // quality
    b.end(at);
}

void handler(Bytes& b, const char* kind, const char* subtype, const char* name) {
    const auto at = b.begin("hdlr");
    b.u32(0);
    b.fourCC(kind);
    b.fourCC(subtype);
    b.fourCC("appl");
    b.u32(0);
    b.u32(0);
    b.pascal(name);
    b.end(at);
}

void dataInformation(Bytes& b) {
    const auto dinf = b.begin("dinf");
    const auto dref = b.begin("dref");
    b.u32(0);
    b.u32(1);
    const auto alis = b.begin("alis");
    b.u32(0x00000001);  // the data is in this file
    b.end(alis);
    b.end(dref);
    b.end(dinf);
}

/// One sample per chunk, every sample the same duration.
void sampleTable(Bytes& b, const Bytes& entry, std::uint32_t count, std::uint32_t sampleDuration,
                 const std::vector<std::uint32_t>& sizes, const std::vector<std::uint64_t>& offsets) {
    const auto stbl = b.begin("stbl");
    const auto stsd = b.begin("stsd");
    b.u32(0);
    b.u32(1);
    b.append(entry);
    b.end(stsd);

    const auto stts = b.begin("stts");
    b.u32(0);
    b.u32(count > 0 ? 1 : 0);
    if (count > 0) {
        b.u32(count);
        b.u32(sampleDuration);
    }
    b.end(stts);

    const auto stsc = b.begin("stsc");
    b.u32(0);
    b.u32(count > 0 ? 1 : 0);
    if (count > 0) {
        b.u32(1);  // from the first chunk on
        b.u32(1);  // one sample a chunk
        b.u32(1);  // the first description
    }
    b.end(stsc);

    const auto stsz = b.begin("stsz");
    b.u32(0);
    b.u32(0);  // sizes differ: listed
    b.u32(static_cast<std::uint32_t>(sizes.size()));
    for (const auto s : sizes) b.u32(s);
    b.end(stsz);

    const bool wide = !offsets.empty() && *std::max_element(offsets.begin(), offsets.end()) >
                                              std::numeric_limits<std::uint32_t>::max();
    const auto stco = b.begin(wide ? "co64" : "stco");
    b.u32(0);
    b.u32(static_cast<std::uint32_t>(offsets.size()));
    for (const auto o : offsets) {
        if (wide) {
            b.u64(o);
        } else {
            b.u32(static_cast<std::uint32_t>(o));
        }
    }
    b.end(stco);
    b.end(stbl);
}

void videoTrack(Bytes& b, const Movie& m) {
    const auto trak = b.begin("trak");
    trackHeader(b, m, VIDEO_TRACK, m.width, m.height);
    if (m.timecode) {
        const auto tref = b.begin("tref");
        const auto tmcd = b.begin("tmcd");
        b.u32(TIMECODE_TRACK);
        b.end(tmcd);
        b.end(tref);
    }
    const auto mdia = b.begin("mdia");
    mediaHeader(b, m);
    handler(b, "mhlr", "vide", "Video Media Handler");
    const auto minf = b.begin("minf");
    const auto vmhd = b.begin("vmhd");
    b.u32(0x00000001);
    b.u16(0x0040);  // dither copy
    b.u16(0x8000);
    b.u16(0x8000);
    b.u16(0x8000);
    b.end(vmhd);
    handler(b, "dhlr", "alis", "Data Handler");
    dataInformation(b);
    sampleTable(b, m.sampleEntry, static_cast<std::uint32_t>(m.sizes.size()), m.sampleDuration, m.sizes, m.offsets);
    b.end(minf);
    b.end(mdia);
    b.end(trak);
}

void timecodeTrack(Bytes& b, const Movie& m) {
    const Timecode& tc = *m.timecode;
    const auto trak = b.begin("trak");
    trackHeader(b, m, TIMECODE_TRACK, 0, 0);
    const auto mdia = b.begin("mdia");
    mediaHeader(b, m);
    handler(b, "mhlr", "tmcd", "Time Code Media Handler");
    const auto minf = b.begin("minf");
    const auto gmhd = b.begin("gmhd");
    const auto gmin = b.begin("gmin");
    b.u32(0);
    b.u16(0x0040);
    b.u16(0x8000);
    b.u16(0x8000);
    b.u16(0x8000);
    b.u16(0);  // balance
    b.u16(0);
    b.end(gmin);
    const auto tmcd = b.begin("tmcd");
    const auto tcmi = b.begin("tcmi");
    b.u32(0);
    b.u16(0);   // font
    b.u16(0);   // face
    b.u16(12);  // size
    b.u16(0);
    b.zeros(6);  // text colour: black
    b.u16(0xFFFF);
    b.u16(0xFFFF);
    b.u16(0xFFFF);  // background: white
    b.pascal("Lucida Grande");
    b.end(tcmi);
    b.end(tmcd);
    b.end(gmhd);
    handler(b, "dhlr", "alis", "Data Handler");
    dataInformation(b);

    Bytes entry;
    const auto at = entry.begin("tmcd");
    entry.zeros(6);
    entry.u16(1);  // data reference
    entry.u32(0);
    entry.u32(tc.flags);
    entry.u32(tc.timescale);
    entry.u32(tc.frameDuration);
    entry.u8(tc.framesPerSecond);
    entry.u8(0);
    entry.end(at);
    sampleTable(b, entry, 1, clamp32(duration(m)), {4}, {tc.sampleOffset});
    b.end(minf);
    b.end(mdia);
    b.end(trak);
}

// --- Reading ---------------------------------------------------------------------

struct Box {
    std::string type;
    const std::uint8_t* body = nullptr;
    std::size_t size = 0;  // of the body
};

/// The boxes in [data, data + size), in order; false if one overruns.
bool children(const std::uint8_t* data, std::size_t size, std::vector<Box>& out) {
    out.clear();
    std::size_t at = 0;
    while (at + 8 <= size) {
        std::uint64_t length = be32(data + at);
        std::size_t header = 8;
        if (length == 1) {
            if (at + 16 > size) return false;
            length = be64(data + at + 8);
            header = 16;
        } else if (length == 0) {
            length = size - at;
        }
        if (length < header || length > size - at) return false;
        out.push_back({fourCCAt(data + at + 4), data + at + header, static_cast<std::size_t>(length) - header});
        at += static_cast<std::size_t>(length);
    }
    return true;
}

const Box* find(const std::vector<Box>& boxes, const char* type) {
    for (const auto& b : boxes) {
        if (b.type == type) return &b;
    }
    return nullptr;
}

/// The box at `path` ("mdia/minf/stbl") inside `box`, or nothing.
std::optional<Box> descend(const Box& box, std::initializer_list<const char*> path) {
    Box at = box;
    std::vector<Box> list;
    for (const char* type : path) {
        if (!children(at.body, at.size, list)) return std::nullopt;
        const Box* next = find(list, type);
        if (next == nullptr) return std::nullopt;
        at = *next;
    }
    return at;
}

struct Track {
    std::string kind;  // the media handler's subtype: "vide", "tmcd"...
    std::uint32_t timescale = 0;
    std::vector<std::uint8_t> entry;  // the first sample description, whole
    std::vector<std::pair<std::uint32_t, std::uint32_t>> times;  // count, duration
    std::vector<std::uint64_t> offsets;
    std::vector<std::uint32_t> sizes;
};

bool readTrack(const Box& trak, Track& t) {
    const auto mdhd = descend(trak, {"mdia", "mdhd"});
    const auto hdlr = descend(trak, {"mdia", "hdlr"});
    const auto stbl = descend(trak, {"mdia", "minf", "stbl"});
    if (!mdhd || !hdlr || !stbl || hdlr->size < 12 || mdhd->size < 24) return false;
    t.kind = fourCCAt(hdlr->body + 8);
    t.timescale = mdhd->body[0] == 1 ? be32(mdhd->body + 20) : be32(mdhd->body + 12);

    std::vector<Box> table;
    if (!children(stbl->body, stbl->size, table)) return false;
    const Box* stsd = find(table, "stsd");
    const Box* stts = find(table, "stts");
    const Box* stsc = find(table, "stsc");
    const Box* stsz = find(table, "stsz");
    const Box* stco = find(table, "stco");
    const Box* co64 = find(table, "co64");
    if (stsd == nullptr || stts == nullptr || stsc == nullptr || stsz == nullptr || (stco == nullptr && co64 == nullptr))
        return false;

    if (stsd->size < 16 || be32(stsd->body + 4) < 1) return false;
    const std::uint32_t entrySize = be32(stsd->body + 8);
    if (entrySize < 16 || entrySize > stsd->size - 8) return false;
    t.entry.assign(stsd->body + 8, stsd->body + 8 + entrySize);

    if (stts->size < 8) return false;
    const std::uint32_t timeCount = be32(stts->body + 4);
    if (std::uint64_t{timeCount} * 8 > stts->size - 8) return false;
    for (std::uint32_t i = 0; i < timeCount; ++i) {
        t.times.emplace_back(be32(stts->body + 8 + i * 8), be32(stts->body + 12 + i * 8));
    }

    if (stsz->size < 12) return false;
    const std::uint32_t uniform = be32(stsz->body + 4);
    const std::uint32_t count = be32(stsz->body + 8);
    if (uniform == 0 && std::uint64_t{count} * 4 > stsz->size - 12) return false;
    t.sizes.resize(count, uniform);
    if (uniform == 0) {
        for (std::uint32_t i = 0; i < count; ++i) t.sizes[i] = be32(stsz->body + 12 + i * 4);
    }

    std::vector<std::uint64_t> chunks;
    const Box* offsets = co64 != nullptr ? co64 : stco;
    const std::size_t width = co64 != nullptr ? 8 : 4;
    if (offsets->size < 8) return false;
    const std::uint32_t chunkCount = be32(offsets->body + 4);
    if (std::uint64_t{chunkCount} * width > offsets->size - 8) return false;
    for (std::uint32_t i = 0; i < chunkCount; ++i) {
        const std::uint8_t* p = offsets->body + 8 + i * width;
        chunks.push_back(width == 8 ? be64(p) : be32(p));
    }

    // Samples run through the chunks, each chunk's size from the run it's in.
    if (stsc->size < 8) return false;
    const std::uint32_t runs = be32(stsc->body + 4);
    if (std::uint64_t{runs} * 12 > stsc->size - 8) return false;
    std::size_t sample = 0;
    for (std::uint32_t r = 0; r < runs && sample < count; ++r) {
        const std::uint32_t firstChunk = be32(stsc->body + 8 + r * 12);
        const std::uint32_t perChunk = be32(stsc->body + 12 + r * 12);
        const std::uint32_t lastChunk = r + 1 < runs ? be32(stsc->body + 8 + (r + 1) * 12) - 1 : chunkCount;
        if (firstChunk == 0) return false;
        for (std::uint32_t c = firstChunk; c <= lastChunk && c <= chunkCount && sample < count; ++c) {
            std::uint64_t at = chunks[c - 1];
            for (std::uint32_t s = 0; s < perChunk && sample < count; ++s, ++sample) {
                t.offsets.push_back(at);
                at += t.sizes[sample];
            }
        }
    }
    return t.offsets.size() == t.sizes.size();
}

} // namespace

Bytes animationSampleEntry(std::uint32_t width, std::uint32_t height, bool alpha) {
    Bytes b;
    const auto at = b.begin("rle ");
    b.zeros(6);
    b.u16(1);  // data reference
    b.u16(0);  // version
    b.u16(0);  // revision
    b.fourCC("appl");
    b.u32(0);      // temporal quality
    b.u32(0x400);  // spatial quality: lossless
    b.u16(width);
    b.u16(height);
    b.u32(0x00480000);  // 72 dpi
    b.u32(0x00480000);
    b.u32(0);
    b.u16(1);  // a frame a sample
    b.pascal("Animation", 32);
    b.u16(alpha ? 32 : 24);
    b.u16(0xFFFF);  // no colour table
    const auto colr = b.begin("colr");
    b.fourCC("nclc");
    b.u16(1);  // Rec.709 primaries
    b.u16(1);  // Rec.709 transfer
    b.u16(1);  // Rec.709 matrix
    b.end(colr);
    b.end(at);
    return b;
}

Bytes buildMovie(const Movie& m) {
    Bytes b;
    const auto moov = b.begin("moov");
    movieHeader(b, m, m.timecode ? TIMECODE_TRACK + 1 : VIDEO_TRACK + 1);
    videoTrack(b, m);
    if (m.timecode) timecodeTrack(b, m);
    b.end(moov);
    return b;
}

bool readMovie(const std::string& path, Movie& movie, std::string& error) {
    std::ifstream file(pathOf(path), std::ios::binary);
    if (!file) {
        error = "can't open " + path;
        return false;
    }
    // Find the index among the top-level boxes.
    std::vector<std::uint8_t> moov;
    std::uint64_t at = 0;
    for (;;) {
        std::uint8_t head[16];
        file.seekg(static_cast<std::streamoff>(at));
        if (!file.read(reinterpret_cast<char*>(head), 8)) break;
        std::uint64_t length = be32(head);
        std::uint64_t header = 8;
        if (length == 1) {
            if (!file.read(reinterpret_cast<char*>(head + 8), 8)) break;
            length = be64(head + 8);
            header = 16;
        }
        const std::string type = fourCCAt(head + 4);
        if (length == 0 && type != "moov") break;  // to the end: nothing after it
        if (type == "moov") {
            if (length == 0) {
                file.seekg(0, std::ios::end);
                length = static_cast<std::uint64_t>(file.tellg()) - at;
                file.seekg(static_cast<std::streamoff>(at + header));
            }
            if (length < header || length - header > (std::uint64_t{1} << 30)) break;
            moov.resize(static_cast<std::size_t>(length - header));
            if (!file.read(reinterpret_cast<char*>(moov.data()), static_cast<std::streamsize>(moov.size()))) {
                moov.clear();
            }
            break;
        }
        if (length < header) break;
        at += length;
    }
    if (moov.empty()) {
        error = path + " isn't a QuickTime or MPEG-4 movie (no index)";
        return false;
    }
    std::vector<Box> top;
    if (!children(moov.data(), moov.size(), top)) {
        error = path + ": a damaged index";
        return false;
    }
    std::optional<Track> video;
    std::optional<Track> timecode;
    for (const Box& b : top) {
        if (b.type != "trak") continue;
        Track t;
        if (!readTrack(b, t)) continue;
        if (t.kind == "vide" && !video) video = std::move(t);
        else if (t.kind == "tmcd" && !timecode) timecode = std::move(t);
    }
    if (!video) {
        error = path + " has no video track";
        return false;
    }
    const auto& e = video->entry;
    if (e.size() < 86) {
        error = path + ": a damaged video description";
        return false;
    }
    movie.fourCC = fourCCAt(e.data() + 4);
    movie.width = be16(e.data() + 32);
    movie.height = be16(e.data() + 34);
    movie.depth = be16(e.data() + 82);
    movie.timescale = video->timescale;
    movie.sampleDuration = video->times.empty() ? 0 : video->times.front().second;
    movie.offsets = std::move(video->offsets);
    movie.sizes = std::move(video->sizes);
    movie.timecode.reset();
    if (timecode && timecode->entry.size() >= 34 && !timecode->offsets.empty()) {
        const auto& t = timecode->entry;
        Timecode tc;
        tc.flags = be32(t.data() + 20);
        tc.timescale = be32(t.data() + 24);
        tc.frameDuration = be32(t.data() + 28);
        tc.framesPerSecond = t[32];
        tc.sampleOffset = timecode->offsets.front();
        std::uint8_t value[4];
        file.clear();
        file.seekg(static_cast<std::streamoff>(tc.sampleOffset));
        if (file.read(reinterpret_cast<char*>(value), 4)) {
            tc.startFrame = be32(value);
            movie.timecode = tc;
        }
    }
    return true;
}

} // namespace systems::leal::campello_video::quicktime
