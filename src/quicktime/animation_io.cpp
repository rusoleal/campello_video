#include "animation_io.hpp"

#include "animation_codec.hpp"
#include "movie.hpp"

#include <cmath>
#include <fstream>
#include <limits>
#include <numeric>

namespace systems::leal::campello_video::quicktime {

namespace {

// The file: 'ftyp' (20 bytes), 'wide' (8: room for a 64-bit 'mdat' size),
// 'mdat' (its 8-byte header, then the frames), then 'moov', the index.
constexpr std::uint64_t WIDE_AT = 20;
constexpr std::uint64_t MDAT_AT = 28;
constexpr std::uint64_t DATA_AT = 36;

class AnimationWriter final : public VideoWriter {
public:
    AnimationWriter(VideoSettings settings, std::ofstream file) : settings_(settings), file_(std::move(file)) {}

    ~AnimationWriter() override {
        if (!finished_) (void)finish();
    }

    bool addFrame(const std::uint8_t* rgba, std::size_t bytesPerRow) override {
        if (finished_) return fail("the movie is finished");
        if (!error_.empty()) return false;
        if (rgba == nullptr) return fail("no pixels");
        const std::size_t stride = bytesPerRow != 0 ? bytesPerRow : std::size_t{settings_.width} * 4;
        encodeAnimation(rgba, stride, settings_.width, settings_.height, settings_.alpha, sample_);
        if (!file_.write(reinterpret_cast<const char*>(sample_.data()), static_cast<std::streamsize>(sample_.size())))
            return fail("can't write the frame (disk full?)");
        movie_.offsets.push_back(position_);
        movie_.sizes.push_back(static_cast<std::uint32_t>(sample_.size()));
        position_ += sample_.size();
        ++frames_;
        return true;
    }

    bool finish() override {
        if (finished_) return error_.empty();
        finished_ = true;
        const std::uint32_t den = static_cast<std::uint32_t>(settings_.frameRate.denominator);
        const std::uint32_t num = static_cast<std::uint32_t>(settings_.frameRate.numerator);
        const std::uint32_t g = std::gcd(num, den);
        movie_.timescale = num / g;
        movie_.sampleDuration = den / g;
        movie_.width = settings_.width;
        movie_.height = settings_.height;
        movie_.sampleEntry = animationSampleEntry(settings_.width, settings_.height, settings_.alpha);
        if (settings_.timecodeStart && error_.empty()) {
            Timecode tc;
            tc.flags = 0x2u | (settings_.dropFrame ? 0x1u : 0x0u);
            tc.timescale = movie_.timescale;
            tc.frameDuration = movie_.sampleDuration;
            tc.framesPerSecond = static_cast<std::uint8_t>(std::lround(settings_.frameRate.fps()));
            tc.sampleOffset = position_;
            Bytes value;
            value.u32(static_cast<std::uint32_t>(*settings_.timecodeStart));
            if (file_.write(reinterpret_cast<const char*>(value.data.data()), 4)) {
                position_ += 4;
                movie_.timecode = tc;
            } else {
                fail("can't write the timecode");
            }
        }
        if (error_.empty()) {
            // The data's size, in 32 bits if it fits, else over 'wide' in 64.
            const std::uint64_t mdat = position_ - MDAT_AT;
            Bytes header;
            std::uint64_t at = MDAT_AT;
            if (mdat <= std::numeric_limits<std::uint32_t>::max()) {
                header.u32(static_cast<std::uint32_t>(mdat));
            } else {
                at = WIDE_AT;
                header.u32(1);
                header.fourCC("mdat");
                header.u64(position_ - WIDE_AT);
            }
            const Bytes index = buildMovie(movie_);
            file_.seekp(static_cast<std::streamoff>(at));
            file_.write(reinterpret_cast<const char*>(header.data.data()),
                        static_cast<std::streamsize>(header.data.size()));
            file_.seekp(static_cast<std::streamoff>(position_));
            file_.write(reinterpret_cast<const char*>(index.data.data()),
                        static_cast<std::streamsize>(index.data.size()));
            if (!file_) fail("can't write the movie's index");
        }
        file_.close();
        return error_.empty();
    }

    [[nodiscard]] std::int64_t frames() const noexcept override { return frames_; }
    [[nodiscard]] const std::string& error() const noexcept override { return error_; }
    [[nodiscard]] const VideoSettings& settings() const noexcept override { return settings_; }

private:
    bool fail(std::string why) {
        if (error_.empty()) error_ = std::move(why);
        return false;
    }

    VideoSettings settings_;
    std::ofstream file_;
    Movie movie_;
    std::vector<std::uint8_t> sample_;
    std::uint64_t position_ = DATA_AT;
    std::int64_t frames_ = 0;
    bool finished_ = false;
    std::string error_;
};

class AnimationReader final : public VideoReader {
public:
    AnimationReader(Movie movie, std::ifstream file, VideoInfo info)
        : movie_(std::move(movie)), file_(std::move(file)), info_(std::move(info)),
          frame_(std::size_t{info_.width} * info_.height * 4, std::uint8_t{0}) {
        if (!info_.alpha) {
            for (std::size_t i = 3; i < frame_.size(); i += 4) frame_[i] = 255;
        }
    }

    [[nodiscard]] const VideoInfo& info() const noexcept override { return info_; }

    bool readFrame(std::vector<std::uint8_t>& rgba) override {
        if (next_ >= movie_.sizes.size() || !error_.empty()) return false;
        sample_.resize(movie_.sizes[next_]);
        file_.seekg(static_cast<std::streamoff>(movie_.offsets[next_]));
        if (!file_.read(reinterpret_cast<char*>(sample_.data()), static_cast<std::streamsize>(sample_.size()))) {
            error_ = "frame " + std::to_string(next_) + " is cut short";
            return false;
        }
        if (!decodeAnimation(sample_.data(), sample_.size(), info_.width, info_.height, movie_.depth, frame_)) {
            error_ = "frame " + std::to_string(next_) + " is damaged";
            return false;
        }
        ++next_;
        rgba = frame_;
        return true;
    }

    [[nodiscard]] const std::string& error() const noexcept override { return error_; }

private:
    Movie movie_;
    std::ifstream file_;
    VideoInfo info_;
    std::vector<std::uint8_t> frame_;
    std::vector<std::uint8_t> sample_;
    std::size_t next_ = 0;
    std::string error_;
};

} // namespace

std::unique_ptr<VideoWriter> createAnimationWriter(const std::string& path, const VideoSettings& settings,
                                                   std::string& error) {
    error = validate(settings);
    if (!error.empty()) return nullptr;
    if (settings.timecodeStart && *settings.timecodeStart > std::numeric_limits<std::uint32_t>::max()) {
        error = "the timecode start is too large";
        return nullptr;
    }
    std::ofstream file(pathOf(path), std::ios::binary | std::ios::trunc);
    if (!file) {
        error = "can't create " + path;
        return nullptr;
    }
    Bytes head;
    const auto ftyp = head.begin("ftyp");
    head.fourCC("qt  ");
    head.u32(0x20050300);
    head.fourCC("qt  ");
    head.end(ftyp);
    const auto wide = head.begin("wide");
    head.end(wide);
    head.u32(0);  // the data's size, once known
    head.fourCC("mdat");
    if (!file.write(reinterpret_cast<const char*>(head.data.data()), static_cast<std::streamsize>(head.data.size()))) {
        error = "can't write " + path;
        return nullptr;
    }
    return std::make_unique<AnimationWriter>(settings, std::move(file));
}

bool holdsAnimation(const std::string& path) {
    Movie movie;
    std::string error;
    return readMovie(path, movie, error) && movie.fourCC == "rle ";
}

std::unique_ptr<VideoReader> openAnimationReader(const std::string& path, std::string& error) {
    Movie movie;
    if (!readMovie(path, movie, error)) return nullptr;
    if (movie.fourCC != "rle ") {
        error = path + " isn't QuickTime Animation";
        return nullptr;
    }
    if (movie.depth != 24 && movie.depth != 32) {
        error = "only 24- and 32-bit Animation is read, not " + std::to_string(movie.depth) + "-bit";
        return nullptr;
    }
    if (movie.width == 0 || movie.height == 0 || movie.timescale == 0 || movie.sampleDuration == 0) {
        error = path + ": a damaged video description";
        return nullptr;
    }
    std::ifstream file(pathOf(path), std::ios::binary);
    if (!file) {
        error = "can't open " + path;
        return nullptr;
    }
    VideoInfo info;
    info.width = movie.width;
    info.height = movie.height;
    const std::uint32_t g = std::gcd(movie.timescale, movie.sampleDuration);
    info.frameRate = {static_cast<std::int32_t>(movie.timescale / g), static_cast<std::int32_t>(movie.sampleDuration / g)};
    info.frames = static_cast<std::int64_t>(movie.sizes.size());
    info.codec = Codec::animation;
    info.fourCC = movie.fourCC;
    info.alpha = movie.depth == 32;
    if (movie.timecode) {
        info.timecodeStart = movie.timecode->startFrame;
        info.dropFrame = (movie.timecode->flags & 0x1u) != 0;
    }
    return std::make_unique<AnimationReader>(std::move(movie), std::move(file), std::move(info));
}

} // namespace systems::leal::campello_video::quicktime
