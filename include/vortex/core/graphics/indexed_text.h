#pragma once

#include "indexed_blit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace vortex {

// Zero-padded fixed-width field. Extra high digits are discarded. The callback
// receives a column from the left and a digit in [0,9]. Select paint order when
// adjacent images overlap. Field width is independent of the value's range.
enum class DigitOrder { leftFirst,rightFirst };
template<class Emit>
void visitDigits(unsigned value,unsigned width,Emit emit,DigitOrder order=DigitOrder::leftFirst) {
    std::array<unsigned,std::numeric_limits<unsigned>::digits10+1> low{};
    for (auto& digit:low) {
        digit=value%10;
        value/=10;
        if (!value) break;
    }
    for (unsigned i=0;i<width;++i) {
        const auto place=order==DigitOrder::leftFirst ? width-1-i : i;
        emit(width-1-place,place<low.size()?low[place]:0);
    }
}

// Centre a single paragraph in pixel coordinates. Measure returns the
// nonnegative width of a borrowed string with a nondecreasing prefix width.
// Wrap at ASCII spaces only (safe for UTF-8), consuming exactly one separator.
// Keep an oversized first word intact. False stops at invalid measurements,
// invalid coordinates or failed emit(line, left, top). No views are retained.
template<class Measure,class Emit>
bool wrapCentered(std::string_view text,float width,float center,float top,float leading,
                  Measure measure,Emit emit) {
    if (!(width>0) || !(leading>0) || !std::isfinite(width) || !std::isfinite(leading) ||
        !std::isfinite(center) || !std::isfinite(top)) return false;
    while (!text.empty()) {
        auto end=text.find(' ');
        float span=measure(text.substr(0,end));
        if (!(span>=0) || !std::isfinite(span)) return false;
        while (end!=text.npos && span<=width) {
            const auto next=text.find(' ',end+1);
            const float extended=measure(text.substr(0,next));
            if (!(extended>=0) || !std::isfinite(extended)) return false;
            if (extended>width) break;
            span=extended;
            end=next;
        }
        const float left=center-span*.5f;
        if (!std::isfinite(left) || !std::isfinite(top) ||
            !emit(text.substr(0,end),left,top)) return false;
        if (end==text.npos) break;
        text.remove_prefix(end+1);
        top+=leading;
    }
    return true;
}

// A format adapter decodes one token at a byte offset. Advance is the full
// distance to the next origin in source pixels, including letter spacing.
// A gap can break a word. An invisible glyph still consumes its advance and
// reveal position. Tokens may extend GlyphMetrics with arbitrary font data.
enum class GlyphKind { glyph, gap, line, skip, end };
struct GlyphMetrics {
    int advance{};
    std::size_t bytes=1;
    GlyphKind kind=GlyphKind::glyph;
};

enum class TextWrap { none, words, afterGlyph, clipStarts };
struct TextLayout {
    int left{},top{},lineHeight=1;
    int right=std::numeric_limits<int>::max(),bottom=std::numeric_limits<int>::max();
    TextWrap wrap=TextWrap::none;
    int glyphHeight{}; // Optional minimum vertical space, defaults to lineHeight.
    float columnScale=1; // (0,1], forward column mapping as in IndexedTransform.
    bool roundEach{}; // Truncate each scaled advance instead of the accumulated offset.
    std::size_t prefix=std::numeric_limits<std::size_t>::max(); // Raw token limit.
};
struct TextReveal {
    unsigned progress=1,length=1;
    // Ceil the proportional reveal, preserving endpoints and avoiding overflow.
    std::size_t visible(std::size_t count) const {
        if (!length) return 0;
        if (progress>=length) return count;
        return count/length*progress+
            std::size_t((std::uint64_t(count%length)*progress+length-1)/length);
    }
    // Distribute one reveal over ordered, independently aligned lines.
    // measure(line) returns its token count. emit receives the original line,
    // its y coordinate, visible token count and full count, including blanks.
    template<class Lines,class Measure,class Emit>
    void lines(const Lines& input,int y,int lineHeight,Measure measure,Emit emit) const {
        if (lineHeight<=0) throw std::invalid_argument("Invalid text leading");
        std::size_t total=0;
        for (const auto& line:input) {
            const auto count=std::size_t(measure(line));
            if (count>std::numeric_limits<std::size_t>::max()-total)
                throw std::overflow_error("Text reveal too long");
            total+=count;
        }
        auto remaining=visible(total);
        std::int64_t top=y;
        for (const auto& line:input) {
            if (top>std::numeric_limits<int>::max()) throw std::overflow_error("Text line out of range");
            const auto count=std::size_t(measure(line));
            const auto shown=std::min(count,remaining);
            emit(line,int(top),shown,count);
            remaining-=shown;
            top+=lineHeight;
        }
    }
};
struct TextResult { int x,y; bool fits; };

namespace detail {
inline int textCoordinate(std::int64_t value) {
    if (value<std::numeric_limits<int>::min() || value>std::numeric_limits<int>::max())
        throw std::overflow_error("Text coordinate out of range");
    return static_cast<int>(value);
}
}

// A non-owning, allocation-free run over any byte encoding. The decoder is
// copied, called synchronously with (string_view, byte offset) and may be
// called repeatedly during measurement and word fitting. It must return
// consistent metrics and consume at least one byte. Its image views need only
// remain valid until the next decode. See tests/vortex/indexed_text.cpp.
template<class Decode>
class GlyphRun {
public:
    GlyphRun(std::string_view text,Decode decode) : text_(text),decode_(std::move(decode)) {}

    int width() const {
        int longest=0,width=0;
        each([&](const auto& glyph) {
            if (glyph.kind==GlyphKind::line) width=0;
            else if (glyph.kind!=GlyphKind::skip) width=detail::textCoordinate(std::int64_t(width)+glyph.advance);
            longest=std::max(longest,width);
            return true;
        });
        return longest;
    }
    int centered(int extent,bool clampLeft=true) const {
        if (extent<0) throw std::invalid_argument("Invalid text extent");
        const auto offset=(extent-width())/2;
        return clampLeft ? std::max(offset,0) : offset;
    }
    std::size_t count() const {
        std::size_t n=0;
        each([&](const auto&){ ++n;return true; });
        return n;
    }
    // Reveal a byte-timed prefix without cutting a multi-byte glyph. Returned
    // view borrows the original bytes and excludes the first end token.
    std::string_view bytePrefix(std::size_t limit) const {
        std::size_t end=0;
        while (end<limit && end<text_.size()) {
            const auto glyph=read(end);
            if (glyph.kind==GlyphKind::end || glyph.bytes>limit-end) break;
            end+=glyph.bytes;
        }
        return text_.substr(0,end);
    }
    // Explicit line boundaries only, including an empty final line.
    std::size_t lines() const {
        std::size_t n=1;
        each([&](const auto& glyph){ n+=glyph.kind==GlyphKind::line;return true; });
        return n;
    }
    // Explicit line extent before optional reflow. The final row contributes
    // its actual glyph height instead of a complete line interval.
    int height(int lineHeight,int glyphHeight) const {
        if (lineHeight<=0 || glyphHeight<0) throw std::invalid_argument("Invalid text leading");
        const auto gaps=lines()-1;
        if (gaps>std::size_t((std::numeric_limits<int>::max()-glyphHeight)/lineHeight))
            throw std::overflow_error("Text height out of range");
        return int(gaps)*lineHeight+glyphHeight;
    }
    float fit(int available,int trim=0) const {
        if (available<=0 || trim<0) throw std::invalid_argument("Invalid text extent");
        const int extent=width()-trim;
        return extent>available ? float(available)/extent : 1.f;
    }
    // Floating point origins for texture backends. Accumulate scaled advances
    // individually. A false return from the renderer terminates traversal.
    template<class Emit>
    bool visit(float x,float y,float scale,float lineHeight,Emit emit,float tracking=0) const {
        if (!(scale>0) || !std::isfinite(scale) || !std::isfinite(tracking)) return false;
        const float left=x;
        return each([&](const auto& glyph) {
            if (glyph.kind==GlyphKind::line) { x=left;y+=lineHeight*scale; }
            if (glyph.kind==GlyphKind::glyph && !emit(glyph,x,y)) return false;
            if (glyph.kind==GlyphKind::glyph || glyph.kind==GlyphKind::gap)
                x+=(glyph.advance+tracking)*scale;
            return true;
        });
    }

    // Words are fitted in full before any write. Leading gaps are dropped,
    // gaps and controls do not count towards proportional reveal. An oversized
    // word or a line beyond bottom returns fits=false with no drawing. Other
    // modes allow a partial last line, and count controls in the raw prefix.
    // afterGlyph wraps after crossing right, clipStarts drops starts >= right.
    template<class Emit>
    TextResult layout(TextLayout box,Emit emit,TextReveal reveal={}) const {
        if (box.lineHeight<=0 || box.glyphHeight<0 ||
            !(box.columnScale>0 && box.columnScale<=1) ||
            (box.wrap==TextWrap::words && box.columnScale!=1))
            throw std::invalid_argument("Invalid text layout");
        const auto limit=box.glyphHeight ? box.glyphHeight : box.lineHeight;
        const bool words=box.wrap==TextWrap::words;
        const auto scaled = [scale = box.columnScale](std::int64_t length) {
            return scale == 1.f ? length : std::int64_t(float(length) * scale);
        };
        const auto place=[&](bool draw,std::size_t visible,std::size_t& total) {
            int x=box.left,y=box.top;
            std::int64_t advance=0;
            const auto nextLine=[&] {
                x=box.left;advance=0;
                y=detail::textCoordinate(std::int64_t(y)+box.lineHeight);
            };
            const auto fits=[&]{ return std::int64_t(y)+limit<=box.bottom; };
            std::size_t wordEnd = 0, tokens = 0;
            total=0;
            for (std::size_t i=0;i<text_.size() && tokens<box.prefix;++tokens) {
                if (!fits()) return TextResult{x,y,false};
                if (words && i >= wordEnd) {
                    wordEnd = i;
                    const auto width = measureWord(wordEnd, std::int64_t(box.right) - box.left);
                    if (!width) return TextResult{x, y, false};
                    if (*width && x > box.left && x + *width > box.right) nextLine();
                    if (!fits()) return TextResult{x,y,false};
                }
                const auto glyph=read(i);
                i+=glyph.bytes;
                if (glyph.kind==GlyphKind::end) break;
                if (glyph.kind==GlyphKind::skip) continue;
                if (glyph.kind==GlyphKind::line) { nextLine();continue; }
                if ((words && glyph.kind==GlyphKind::gap && x==box.left) ||
                    (box.wrap==TextWrap::clipStarts && x>=box.right)) continue;
                if (glyph.kind==GlyphKind::glyph) {
                    if (draw && total<visible) emit(glyph,x,y);
                    ++total;
                }
                advance+=glyph.advance;
                x=detail::textCoordinate(box.roundEach ? std::int64_t(x)+scaled(glyph.advance)
                                                       : std::int64_t(box.left)+scaled(advance));
                if (box.wrap==TextWrap::afterGlyph && x>box.right) nextLine();
            }
            return TextResult{x,y,!words || fits()};
        };
        std::size_t total=0,visible=std::numeric_limits<std::size_t>::max();
        if (!reveal.length) return {box.left,box.top,false};
        if (words || reveal.progress<reveal.length) {
            const auto result=place(false,0,total);
            if (words && !result.fits) return result;
            visible=reveal.visible(total);
        }
        return place(true,visible,total);
    }
private:
    // Measure the whole word even when only a prefix is visible. Stop at
    // the first glyph that proves it cannot fit on an empty line.
    std::optional<std::int64_t> measureWord(std::size_t& end, std::int64_t available) const {
        std::int64_t width = 0;
        while (end < text_.size()) {
            const auto token = read(end);
            if (token.kind != GlyphKind::glyph) break;
            width += token.advance;
            if (width > available) return std::nullopt;
            end += token.bytes;
        }
        return width;
    }

    auto read(std::size_t i) const {
        auto glyph=decode_(text_,i);
        if (!glyph.bytes || glyph.bytes>text_.size()-i || glyph.advance<0)
            throw std::invalid_argument("Invalid glyph metrics");
        return glyph;
    }
    template<class Visit> bool each(Visit visit) const {
        for (std::size_t i=0;i<text_.size();) {
            const auto glyph=read(i);
            if (glyph.kind==GlyphKind::end) break;
            if (!visit(glyph)) return false;
            i+=glyph.bytes;
        }
        return true;
    }
    std::string_view text_;
    Decode decode_;
};

struct GlyphImage {
    const std::uint8_t* data{};
    int width{},height{},pitch{}; // Zero pitch selects a tightly packed image.
    int x{},y{}; // Placement relative to the pen.
    bool inverted{},columnMajor{};
};
struct GlyphPoint { int x,y; };
struct GlyphMarks {
    const GlyphPoint* points{};
    std::size_t count{};
    int x{},y{};
};
struct BitmapGlyph : GlyphMetrics {
    GlyphImage image{},joined{}; // Optional second image at the same reveal instant.
    GlyphMarks marks{};
};

// Borrowed indexed or RGBA surface, pitch in pixels. All input buffers are
// disjoint from the destination. The source key is checked before optional
// translation. RGBA output requires a 256-entry palette. A null image is
// transparent. Marks use the first visible ink unless explicitly overridden.
// An optional image clip applies only to images; marks use the full surface.
template<class Pixel>
struct TextCanvas {
    static_assert(std::is_same_v<Pixel,std::uint8_t> || std::is_same_v<Pixel,std::uint32_t>);
    Pixel* data;
    int width,height,pitch;
    const std::uint32_t* palette{};
    int key=0;
    const std::uint8_t* translation{};
    std::optional<Pixel> markColor{};
    std::optional<IndexedRect> imageClip{};

    template<class Decode>
    TextResult draw(const GlyphRun<Decode>& run,TextLayout box,TextReveal reveal={}) const {
        if (!data || width<0 || height<0 || pitch<width || key< -1 || key>255 ||
            (sizeof(Pixel)>1 && !palette)) throw std::invalid_argument("Invalid text canvas");
        const auto clip=imageClip.value_or(IndexedRect{0,0,width,height});
        if (clip.x<0 || clip.y<0 || clip.width<0 || clip.height<0 ||
            clip.x>width-clip.width || clip.y>height-clip.height)
            throw std::invalid_argument("Invalid glyph clip");
        const auto color=[&](std::uint8_t i)->Pixel {
            const auto mapped=translation?translation[i]:i;
            if constexpr (sizeof(Pixel)>1) return palette[mapped];
            else return mapped;
        };
        return run.layout(box,[&](const BitmapGlyph& glyph,int x,int y) {
            const auto image=[&](GlyphImage g) {
                if (!g.data || !clip.width || !clip.height) return;
                const auto dx=detail::textCoordinate(std::int64_t(x)+g.x-clip.x);
                const auto dy=detail::textCoordinate(std::int64_t(y)+g.y-clip.y);
                auto* out=data+std::size_t(clip.y)*pitch+clip.x;
                const auto stride=g.pitch?g.pitch:g.columnMajor?g.height:g.width;
                const auto scale=box.columnScale==1.f ? 0.f : box.columnScale;
                const IndexedRect source{0,0,g.width,g.height},dest{dx,dy,g.width,g.height};
                bool ok;
                if constexpr (sizeof(Pixel)==1)
                    ok=blitIndexed(g.data,g.width,g.height,stride,source,out,clip.width,clip.height,pitch,dest,
                                   key,{g.inverted,g.inverted,translation,scale,g.columnMajor});
                else
                    ok=composeIndexed({g.data,g.width,g.height,palette,translation,key},stride,source,
                                      out,clip.width,clip.height,pitch,dest,IndexedSampling::Ratio,
                                      g.inverted,g.inverted,scale,g.columnMajor);
                if (!ok) throw std::invalid_argument("Invalid glyph image");
            };
            image(glyph.image);
            image(glyph.joined);
            if (!glyph.marks.count) return;
            if (!glyph.marks.points) throw std::invalid_argument("Invalid glyph marks");
            const auto ink=markColor ? *markColor : color(firstInk(glyph.image));
            for (std::size_t i=0;i<glyph.marks.count;++i) {
                const auto point=glyph.marks.points[i];
                const auto px=std::int64_t(x)+glyph.marks.x+point.x;
                const auto py=std::int64_t(y)+glyph.marks.y+point.y;
                if (px>=0 && px<width && py>=0 && py<height)
                    data[std::size_t(py)*pitch+px]=ink;
            }
        },reveal);
    }
private:
    std::uint8_t firstInk(GlyphImage g) const {
        if (!g.data) return 0;
        if (g.columnMajor) std::swap(g.width,g.height);
        for (int y=0;y<g.height;++y) {
            const auto* row=g.data+std::size_t(y)*(g.pitch?g.pitch:g.width);
            for (int x=0;x<g.width;++x) if (row[x]!=key) return row[x];
        }
        return 0;
    }
};
} // namespace vortex
