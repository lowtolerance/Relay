#pragma once
#include "model.hpp"
#include <algorithm>
namespace relay::desk {
struct Scene {
    Frame from, blended;
    uint64_t began = 0;
    int kind = 0, duration = 0, previous = -1;
    bool active() const { return kind != 0; }
    void finish() {
        kind = 0;
        from = {};
        blended = {};
        previous = -1;
    }
    static uint32_t mix(uint32_t source, uint32_t dest, unsigned alpha) {
        auto channel = [&](uint32_t mask) {
            return ((((source & mask) * alpha + (dest & mask) * (255-alpha)) / 255) & mask);
        };
        // Compute each byte independently so that carry cannot cross channels.
        return channel(0xff0000u) | channel(0xff00u) | channel(0xffu);
    }
    static void layer(Frame &out, const Frame &src, int start, int limit, int alpha, uint32_t base) {
        for (const auto &img : src.images) {
            if (!img || img->indexed || img->cols < 1 || img->pixels.empty()) continue;
            int first = std::max(img->x, start), last = std::min(img->x+img->cols,limit);
            if(last <= first) continue;
            if(alpha==255 && first==img->x && last==img->x+img->cols) {
                out.images.push_back(img);
                continue;
            }
            int left = (first-img->x)*img->w/img->cols;
            int width = (last-img->x)*img->w/img->cols-left;
            if(width<=0)continue;
            auto part = std::make_shared<Image>();
            part->x = first; part->y = img->y; part->cols = last-first; part->rows = img->rows;
            part->id = img->id; part->w = width; part->h = img->h;
            part->pixels.resize(size_t(width)*img->h);
            for(int y=0;y<img->h;y++){
                auto source = img->pixels.begin()+y*img->w+left;
                auto target = part->pixels.begin()+y*width;
                if(alpha==255) std::copy_n(source,width,target);
                else std::transform(source,source+width,target,[&](uint32_t c){
                    return 0xff000000u|mix(c,base,alpha);
                });
            }
            out.images.emplace_back(std::move(part));
        }
    }
    void step(const Frame &to, int split, int alpha, uint64_t stamp) {
        const int w=to.cols, h=to.rows;
        if(from.cols!=w || from.rows!=h || from.cells.size()!=to.cells.size() ||
            to.cells.size()!=size_t(w*h) || to.cells.empty()) {finish();return;}
        split=std::clamp(split,0,w);
        alpha=std::clamp(alpha,0,255);
        blended.cols=w;blended.rows=h;blended.cursor=false;
        blended.revisions.assign(h,stamp);
        blended.cells.resize(to.cells.size());
        auto base=to.cells[0].bg;
        for(int i=0;i<w*h;i++){
            const int x=i%w;
            auto cell=(x<split?to:from).cells[i];
            if ((x==split && (cell.attr&32)) || (x==split-1 && (cell.attr&16))) {
                cell.ch=U' '; cell.attr=0;
            }
            if(alpha!=255) {
                cell.fg=mix(cell.fg,base,alpha);
                cell.bg=mix(cell.bg,base,alpha);
            }
            blended.cells[i]=cell;
        }
        blended.images.clear();
        layer(blended,to,0,split,alpha,base);
        layer(blended,from,split,w,alpha,base);
    }
};
} // namespace relay::desk
