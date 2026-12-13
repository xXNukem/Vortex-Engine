#include "wall_demo.h"

#include "effect_fixture.h"

#include <vortex/core/math/constants.h>
#include <vortex/gpu/copy_pass.h>
#include <vortex/gpu/device.h>
#include <vortex/gpu/materials.h>
#include <vortex/gpu/planes.h>
#include <vortex/gpu/postprocess.h>
#include <vortex/gpu/render_pass.h>
#include <vortex/gpu/sprites.h>
#include <vortex/gpu/surface_effects.h>
#include <vortex/gpu/texture_upload.h>
#include <vortex/gpu/walls.h>
#include <vortex/render/first_person/render_workers.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {
using namespace vortex;
namespace fp = first_person;
constexpr int tileWidth = 37, tileHeight = 63;
struct Segment { Point a,b; Uint16 material; };
constexpr Segment segments[] = {
    {{235,-270},{235,250},0}, {{235,250},{-65,154},1},
    {{-95,-137},{235,-270},1}, {{87,-42},{142,36},2}
};

struct Scene {
    PreparedRayScene rays;
    std::array<Texture,3> tiles;
    CameraPose camera{};
    bool planesEnabled{};
    bool flatFloor{};
    bool lightingDemo{};
    WallAttenuation attenuation{};
    double spriteReferenceHeight = 150;
    double door{};
    bool reverse{};
    static constexpr Rgb flatWall{253,129,17};
    enum MaterialId : std::size_t { PatternedPlane=3, FlatPlane, FlatWall };
    std::size_t wallId(const RayHit& hit) const {
        return lightingDemo && hit.type==2 && hit.segmentPosition<0.7 ? std::size_t(FlatWall) : std::size_t(hit.type);
    }
    static constexpr double repeat = 48;
    Texture patterned{tileWidth,tileHeight,{}}, solid{1,1,{{190,125,241}}};
    PlaneBank planeBank;
    void materials(bool flat,bool cpuReference) {
        flatFloor = flat;
        if (cpuReference) planeBank = flat ? PlaneBank{solid,patterned} : PlaneBank{patterned,solid};
    }
    Scene() {
        for (int y=0;y<tileHeight;++y) for (int x=0;x<tileWidth;++x)
            patterned.pixels.push_back({Uint8(15+5*x),Uint8(8+3*y),241});
        for (int i=0;i<3;++i) {
            auto& t = tiles[i];
            t.width = tileWidth;
            t.height = tileHeight;
            for (int y=0;y<t.height;++y) for (int x=0;x<t.width;++x) {
                bool mortar = y%9 == 0 || (x+(y/9%2)*5)%12 == 0;
                t.pixels.push_back(mortar ? Rgb{25,24,30} :
                    Rgb{Uint8(170-i*45+x%9), Uint8(65+i*48), Uint8(45+y%23+i*32)});
            }
        }
    }
    fp::View view(int w,int h,double phase,bool distantOnly=false) {
        camera = {12*std::sin(phase), 24*std::sin(phase*0.7), 0.19*std::cos(phase)};
        if (reverse) camera = {270, 0, math::pi};
        rays.walls.clear();
        for (auto s : segments) {
            if(s.material==0) {s.a.x+=door;s.b.x+=door;}
            if (planesEnabled && s.material == 0) s.b.y = 25; // Opening exposes the horizon.
            if (distantOnly && s.material == 2) continue;
            rays.walls.push_back(prepareRaySurface(s.a,s.b,{camera.x,camera.y},s.material,1));
        }
        double focal = w*0.65;
        return {camera,{w,h,std::cos(camera.angle),std::sin(camera.angle),w/(2*focal),focal,32},76,focal,rays,nullptr,attenuation,spriteReferenceHeight};
    }
    static int texX(const RayHit& hit) {
        return std::clamp(int(hit.segmentPosition*hit.textureSpan*tileWidth),0,tileWidth-1);
    }
    static fp::WallSample sample(const void* ptr,const RayHit& hit) {
        const auto& scene=*static_cast<const Scene*>(ptr);
        if (scene.wallId(hit)==FlatWall) return {nullptr,0,flatWall};
        return {&scene.tiles[hit.type],texX(hit),{}};
    }
};

struct Release {
    SDL_GPUDevice* device;
    void operator()(SDL_GPUTexture* texture) const { SDL_ReleaseGPUTexture(device, texture); }
    void operator()(SDL_GPUTransferBuffer* transfer) const { SDL_ReleaseGPUTransferBuffer(device, transfer); }
};

using Image = std::unique_ptr<SDL_GPUTexture, Release>;
using Download = std::unique_ptr<SDL_GPUTransferBuffer, Release>;

Download readbackBuffer(SDL_GPUDevice* gpu, int width, int height) {
    if (width <= 0 || height <= 0) {
        SDL_SetError("Invalid demo readback dimensions");
        return {nullptr, Release{gpu}};
    }
    const auto bytes = Uint64(width) * Uint64(height) * 4;
    if (bytes > std::numeric_limits<Uint32>::max()) {
        SDL_SetError("Demo readback exceeds the transfer buffer limit");
        return {nullptr, Release{gpu}};
    }
    const SDL_GPUTransferBufferCreateInfo info{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, Uint32(bytes), 0};
    return {SDL_CreateGPUTransferBuffer(gpu, &info), Release{gpu}};
}

Uint32 readOpaque(const Uint8* pixel, bool bgra) {
    return packOpaqueRgb(pixel[bgra ? 2 : 0], pixel[1], pixel[bgra ? 0 : 2]);
}

Image image(SDL_GPUDevice* gpu, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage, int w, int h) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = w;
    info.height = h;
    info.layer_count_or_depth = info.num_levels = 1;
    return {SDL_CreateGPUTexture(gpu, &info), Release{gpu}};
}

struct Demo {
    SDL_GPUDevice* gpu;
    SDL_GPUTextureFormat format;
    gpu::Walls walls{gpu};
    Scene scene{};
    gpu::Planes planes{gpu};
    sprites::Bank bank{};
    gpu::Sprites sprites{gpu};
    std::vector<sprites::Instance> objects{};
    std::vector<double> columnDepth{};
    bool spriteMode{},effectMode{},fishMode{};
    gpu::Postprocess post{gpu};
    gpu::SurfaceEffects paint{gpu};
    EffectFixture fixture{};
    double effectPrep{},effectUpload{},spritePrep{};

    void spriteBank() {
        for (int k=0;k<3;++k) {
            sprites::Image im;
            im.texture.width=13+k*2;
            im.texture.height=19-k;
            im.anchorX=4+k;
            im.anchorY=im.texture.height-2;
            for (int y=0;y<im.texture.height;++y) for (int x=0;x<im.texture.width;++x) {
                im.texture.pixels.push_back({Uint8(15+x*7),Uint8(12+y*9),Uint8(210+k)});
                im.indices.push_back((x+y+k)%5 && (x!=1 || y<4) ? 42 : 0);
            }
            bank.images.push_back(std::move(im));
        }
    }
    void populate(std::size_t count) {
        objects={{85,22,10,31,0},{85,22,10,31,1,true},{85+4e-9,22,10,31,2,false,true,false,true},
            {125,36,13,39,1,false,true},{165,-8,69,34,0},{48,-38,0,45,2,true,true},
            {114.5,-3,30,8,2,false,false,true},{55,8,12,60,1,false,false,false,false,8}};
        for (std::size_t n=objects.size();n<count;++n)
            objects.push_back({double(45+n*23%137),double(int(n*31%201)-100),double(4+n*5%34),
                double(8+n*7%25),n%3,(n&1)!=0,(n&2)!=0});
    }
    gpu::Materials materials{gpu};
    static gpu::WallTexels atlasColumn(const void* ctx,const RayHit& hit) {
        auto& d=*static_cast<const Demo*>(ctx);
        return d.materials.wall(d.scene.wallId(hit),Scene::texX(hit));
    }
    Image depth{nullptr, Release{gpu}};
    int width{},height{};
    bool good = true;
    double phase{};
    planes::Projection projection{};
    bool prepare() {
        auto view = scene.view(width,height,phase);
        projection = {width,height,view.planeAndSpriteFocal,view.projection.eyeHeight,view.wallHeight};
        if (!walls.prepare(view,atlasColumn,this,spriteMode ? &columnDepth : nullptr)) return false;
        if(effectMode) {
            Uint64 start=SDL_GetTicksNS();
            if(!paint.prepare(view,fixture.marks,fixture.palette,columnDepth)) return false;
            effectPrep=(SDL_GetTicksNS()-start)/1e6;
        }
        if(!spriteMode) return true;
        auto start=effectMode?SDL_GetTicksNS():0;
        bool ok=sprites.prepare(view.camera,{width,height,projection.focal,projection.eyeHeight,columnDepth.data(),view.spriteReferenceHeight},objects);
        if(effectMode) spritePrep=(SDL_GetTicksNS()-start)/1e6;
        return ok;
    }
    bool upload(SDL_GPUCommandBuffer* cmd) {
        if(!walls.upload(cmd) || (spriteMode && !sprites.upload(cmd))) return false;
        if(!effectMode) return true;
        const auto start=SDL_GetTicksNS();
        bool ok=paint.upload(cmd);
        effectUpload=(SDL_GetTicksNS()-start)/1e6;
        return ok;
    }
    bool init() {
        if (spriteMode) {
            spriteBank();
            populate(8);
            if(effectMode) {fixture.init(bank);fixture.reset(50,false,true);if(!paint.initialize(format)) return false;}
            if (!sprites.initialize(format,bank)) return false;
        }
        if (!walls.initialize(format)) return false;
        if (scene.planesEnabled && !planes.initialize(format)) return false;
        std::vector<gpu::SurfaceMaterial> sources;
        sources.reserve(scene.tiles.size() + (scene.planesEnabled ? 2 : 0) + (scene.lightingDemo ? 1 : 0));
        for (const auto& t:scene.tiles) sources.push_back({&t,{}});
        if (scene.planesEnabled) {
            sources.push_back({&scene.patterned,{}});
            sources.push_back({nullptr,scene.solid.pixels.front()});
        }
        if (scene.lightingDemo) sources.push_back({nullptr,Scene::flatWall});
        return materials.initialize(sources);
    }
    bool resize(int w,int h) {
        if (w == width && h == height) return true;
        auto next = image(gpu,SDL_GPU_TEXTUREFORMAT_D32_FLOAT,SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET,w,h);
        if (!next) return false;
        depth = std::move(next);
        width = w;
        height = h;
        return true;
    }
    bool render(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* color, bool load=false) {
        SDL_GPUColorTargetInfo target{};
        target.texture = color;
        target.load_op = load ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        target.clear_color.a = 1;
        SDL_GPUDepthStencilTargetInfo z{};
        z.texture = depth.get();
        z.load_op = target.load_op;
        z.store_op = SDL_GPU_STOREOP_STORE;
        return gpu::recordRenderPass(cmd,target,&z,[&](SDL_GPURenderPass* pass) {
            walls.draw(cmd,pass,materials.binding());
            if (scene.planesEnabled && !load) {
                auto texture=materials.tile(Scene::PatternedPlane), solid=materials.tile(Scene::FlatPlane);
                planes.draw(cmd,pass,scene.camera,projection,
                    Scene::repeat,materials.binding(),scene.flatFloor ? solid : texture,scene.flatFloor ? texture : solid);
            }
            if(effectMode && !load) paint.draw(cmd,pass);
            if (spriteMode && !load) sprites.draw(cmd,pass);
        });
    }
    static void frame(void* data,SDL_GPUCommandBuffer* cmd,SDL_GPUTexture* color,Uint32 w,Uint32 h) noexcept {
        auto& d = *static_cast<Demo*>(data);
        try {
            d.good = d.resize(w, h) && d.prepare() && d.upload(cmd);
            if (!d.good) return;
            if (d.fishMode) {
                d.good = d.post.prepare(d.format, w, h, {1.0, 0.625}) &&
                         d.render(cmd, d.post.sceneTarget(color)) && d.post.tryComposite(cmd, color);
            } else {
                d.good = d.render(cmd, color);
            }
        } catch (const std::exception& e) {
            d.good = SDL_SetError("%s", e.what());
        } catch (...) {
            d.good = SDL_SetError("GPU demo frame failed");
        }
    }

    bool completed(SDL_GPUCommandBuffer* cmd) {
        auto* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence) return false;
        bool ok = SDL_WaitForGPUFences(gpu,true,&fence,1);
        SDL_ReleaseGPUFence(gpu,fence);
        return ok;
    }

    // Consumes the command buffer. If recording fails, no fence is submitted.
    bool downloadTarget(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* texture, SDL_GPUTransferBuffer* transfer) {
        SDL_GPUTextureRegion region{};
        region.texture = texture;
        region.w = width;
        region.h = height;
        region.d = 1;
        SDL_GPUTextureTransferInfo out{};
        out.transfer_buffer = transfer;
        if (!vortex::gpu::recordCopyPass(cmd, [&](SDL_GPUCopyPass* copy) {
                SDL_DownloadFromGPUTexture(copy, &region, &out);
            })) {
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        return completed(cmd);
    }

    bool checkSpriteDepth(SDL_GPUTransferBuffer* download, const fp::View& view,
                          const fp::RenderBuffers& buffers, const std::vector<Uint32>& unpainted) {
        // Reuse the completed color transfer for the D32 check.
        auto* cmd = SDL_AcquireGPUCommandBuffer(gpu);
        if (!cmd || !downloadTarget(cmd, depth.get(), download)) return false;
        auto* z=static_cast<const float*>(SDL_MapGPUTransferBuffer(gpu,download,false));
        if (!z) return false;
        std::size_t badDepth=0, spritePixels=0;
        for (int y=0;y<height;++y) {
            auto projected=planes::projectRow(view.camera,projection,y);
            float planeZ=projected ? float(1/(1+projected->depth)) : 0;
            for (int x=0;x<width;++x) {
                std::size_t pixel=std::size_t(y)*width+x;
                Uint32 blue=(unpainted[pixel] >> 8) & 255;
                bool sprite=blue>=210 && blue<=212;
                spritePixels+=sprite;
                auto cover=buffers.wallCoverage[x];
                bool surface=sprite || (y>=cover.first && y<cover.second);
                float expected=surface ? float(1/(1+buffers.depth[pixel])) : planeZ;
                float tolerance=surface ? 0 : 4*std::numeric_limits<float>::epsilon()*expected;
                badDepth+=!(std::abs(z[pixel]-expected)<=tolerance);
            }
        }
        SDL_UnmapGPUTransferBuffer(gpu,download);
        std::printf("spritePixels=%zu depthErrors=%zu ",spritePixels,badDepth);
        if ((!spritePixels && !scene.reverse) || badDepth) return SDL_SetError("Sprite depth comparison failed");
        return true;
    }

    bool paintReference(const fp::View& view, fp::SceneStyle base, fp::RenderBuffers& buffers,
                        std::vector<Uint32>& clean, std::vector<Uint32>& gpuBaseOracle) {
        base.decals = nullptr;
        if (!fp::render(view, base, clean, buffers)) return false;
        // Isolate paint from preexisting CPU/GPU wall/plane UV differences.
        gpuBaseOracle.resize(clean.size());
        {
            auto baseImage = image(gpu, format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height);
            auto baseRead = readbackBuffer(gpu, width, height);
            auto baseDepth = image(gpu, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                   SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height);
            if (!baseImage || !baseRead || !baseDepth) return false;
            auto* cb = SDL_AcquireGPUCommandBuffer(gpu);
            if (!cb) return false;
            if (!prepare() || !upload(cb)) {
                SDL_CancelGPUCommandBuffer(cb);
                return false;
            }
            spriteMode = effectMode = false;
            std::swap(depth, baseDepth);
            const bool rendered = render(cb, baseImage.get());
            std::swap(depth, baseDepth);
            spriteMode = effectMode = true;
            if (!rendered) {
                SDL_CancelGPUCommandBuffer(cb);
                return false;
            }
            if (!downloadTarget(cb, baseImage.get(), baseRead.get())) return false;

            const auto* data = static_cast<const Uint8*>(SDL_MapGPUTransferBuffer(gpu, baseRead.get(), false));
            if (!data) return false;
            const bool bgra = format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
            for (std::size_t i = 0; i < clean.size(); ++i)
                gpuBaseOracle[i] = readOpaque(data + 4 * i, bgra);
            SDL_UnmapGPUTransferBuffer(gpu, baseRead.get());
        }
        first_person::RenderWorkers serial(1);
        serial.composeDecals(view,fixture.marks,fixture.palette.data(),fixture.palette.size(),gpuBaseOracle,buffers);
        for(std::size_t i=0;i<clean.size();++i) {
            auto blue=(clean[i]>>8)&255;
            if(blue>=210 && blue<=212) gpuBaseOracle[i]=clean[i];
        }
        return true;
    }

    bool check(SDL_GPUTexture* color,SDL_GPUTransferBuffer* download,std::vector<Uint32>* cpuScene) {
        // Draw the distant walls again after the foreground, loading both attachments.
        auto* cmd = SDL_AcquireGPUCommandBuffer(gpu);
        if (!cmd) return false;
        if (!walls.prepare(scene.view(width,height,phase,true),atlasColumn,this) || !walls.upload(cmd)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        if(!render(cmd,color,true)) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        if (!downloadTarget(cmd, color, download)) return false;

        std::vector<Uint32> cpu;
        fp::RenderBuffers buffers;
        fp::SceneStyle style{};
        style.wallMaterial = Scene::sample;
        style.wallContext = &scene;
        style.ceilingColor = style.floorColor = 255;
        if (scene.planesEnabled) {
            style.planes = &scene.planeBank;
            style.planeRepeat = Scene::repeat;
        }
        if(effectMode) {style.decals=&fixture.marks;style.decalMaterials=fixture.palette.data();style.decalMaterialCount=fixture.palette.size();}
        fp::SpriteLayer layer{&bank,&objects};
        if (spriteMode) { style.layers=&layer; style.layerCount=1; }
        auto view = scene.view(width,height,phase);
        if (scene.planesEnabled) {
            fp::RenderWorkers workers(8);
            Uint64 start = 0;
            for (int n=0;n<9;++n) {
                if (n==1) start = SDL_GetTicksNS();
                if (!workers.render(view,style,cpu,buffers)) return false;
            }
            std::printf("CPU8=%.3f ms ",(SDL_GetTicksNS()-start)/8e6);
        }
        if (!fp::render(view,style,cpu,buffers)) return false;
        std::vector<Uint32> clean, gpuBaseOracle;
        if (effectMode && !paintReference(view, style, buffers, clean, gpuBaseOracle)) return false;
        if (cpuScene) *cpuScene = cpu;
        const auto* bytes = static_cast<const Uint8*>(SDL_MapGPUTransferBuffer(gpu, download, false));
        if (!bytes) return false;
        std::size_t planeUV = 0, seams = 0, roundoff=0,paintBad=0,oracleErrors=0,paintPixels=0;
        double maxBoundaryDistance = 0;
        std::size_t differences = 0, coverage = 0, uv = 0, shade = 0;
        int worst = 0;
        bool bgra = format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
        for (std::size_t i=0;i<cpu.size();++i) {
            int r = bytes[4*i+(bgra?2:0)], g = bytes[4*i+1], b = bytes[4*i+(bgra?0:2)];
            Uint32 c = cpu[i];
            int error = std::max({std::abs(r-int(c>>24)),std::abs(g-int((c>>16)&255)),std::abs(b-int((c>>8)&255)),std::abs(int(bytes[4*i+3])-255)});
            differences += error != 0;
            if(effectMode) {
                oracleErrors+=packOpaqueRgb(r,g,b)!=gpuBaseOracle[i] || bytes[4*i+3]!=255;
                paintPixels+=cpu[i]!=clean[i];
            }
            if(effectMode && c!=clean[i]) {
                if(error) {
                    auto expected=gpuBaseOracle[i];
                    int paintError=std::max({std::abs(r-int(expected>>24)),std::abs(g-int((expected>>16)&255)),std::abs(b-int((expected>>8)&255))});
                    if(paintError<=1) ++roundoff;
                    else if (paintBad++ < 6) {
                        std::printf(" paint(%zu,%zu cpu=%08" PRIx32 " gpu=%d,%d,%d err=%d oracle=%08"
                                    PRIx32 ")", i % width, i / width, c, r, g, b, error, expected);
                    }
                }
                continue;
            }
            coverage += ((r|g|b)==0) != (c==255);
            bool cpuPlane = ((c>>8)&255)==241;
            coverage += cpuPlane != (b==241);
            worst = std::max(worst,error);
            if (bytes[4*i+3]!=255) continue; // An alpha mismatch must remain unexplained.
            if (error && spriteMode && ((b>=210 && b<=212) || (((c>>8)&255)>=210 && ((c>>8)&255)<=212))) continue;
            if (error && cpuPlane && b==241) {
                // The diagnostic texture encodes X and Y in distinct color channels.
                int x = int(i%width), y = int(i/width);
                auto row = planes::projectRow(view.camera,projection,y);
                if (!row) continue;
                auto& tile = row->ceiling ? scene.planeBank.ceiling : scene.planeBank.floor;
                if (tile.width==1 || r<15 || g<8 || (r-15)%5 || (g-8)%3) continue;
                bool wrapped = false;
                auto nearEdge = [&](double world,int size,int observed) {
                    if (observed<0 || observed>=size) return false;
                    double cell = world/Scene::repeat*size;
                    double start = std::floor(cell);
                    int expected = (int(std::fmod(start,size))+size)%size;
                    if (observed==expected) return true;
                    int direction = cell-start<0.5 ? -1 : 1;
                    if ((expected+direction+size)%size!=observed) return false;
                    double gap = std::abs(cell-std::round(cell));
                    // Bound float multiply/add/divide rounding, including ray cancellation.
                    double tolerance = 8*std::numeric_limits<float>::epsilon()*size*
                        (1+row->depth/Scene::repeat*(1+width/projection.focal));
                    if (gap>std::min(tolerance,0.25)) return false;
                    maxBoundaryDistance = std::max(maxBoundaryDistance,gap);
                    wrapped |= std::abs(expected-observed)>1;
                    return true;
                };
                if (nearEdge(row->x+x*row->stepX,tile.width,(r-15)/5) &&
                    nearEdge(row->y+x*row->stepY,tile.height,(g-8)/3)) {
                    ++planeUV;
                    seams += wrapped;
                }
            } else if (error && c != 255 && !cpuPlane) {
                int x = int(i%width), y = int(i/width);
                auto hit = castPreparedSceneRay(scene.rays, fp::columnRay(view.projection,x));
                auto p = projectWall(height,view.projection.focal,view.projection.eyeHeight,view.wallHeight,hit.distance);
                double span = p.unclippedBottom-p.unclippedTop;
                int cpuRow = std::clamp(int((y+0.5-p.unclippedTop)/span*tileHeight),0,tileHeight-1);
                int gpuRow = std::clamp(int((y+0.5f-float(p.unclippedTop))*float(tileHeight/span)),0,tileHeight-1);
                auto texel = scene.wallId(hit)==Scene::FlatWall ? Scene::flatWall : scene.tiles[hit.type].pixels[gpuRow*tileWidth+Scene::texX(hit)];
                float attenuation = float(distanceShade(p.depth,view.wallAttenuation));
                if (int(texel.r*attenuation)==r && int(texel.g*attenuation)==g && int(texel.b*attenuation)==b) {
                    if (scene.wallId(hit)!=Scene::FlatWall && cpuRow != gpuRow) ++uv;
                    else ++shade;
                }
            }
        }
        if (scene.lightingDemo && !effectMode) {
            std::array<bool,256> redLevels{};
            std::size_t flatPixels=0, flatErrors=0;
            for (int x=0;x<width;++x) {
                const auto hit=castPreparedSceneRay(scene.rays,fp::columnRay(view.projection,x));
                if (!std::isfinite(hit.distance) || scene.wallId(hit)!=Scene::FlatWall) continue;
                const Uint32 expected=rgbaPixel(Scene::flatWall,distanceShade(std::max(.01,hit.distance),view.wallAttenuation));
                const auto span=buffers.wallCoverage[x];
                for (int y=span.first;y<span.second;++y) {
                    const std::size_t i=std::size_t(y)*width+x;
                    if (cpu[i]!=expected) continue; // An ordered sprite covers this wall sample.
                    ++flatPixels;
                    redLevels[expected>>24]=true;
                    flatErrors+=bytes[4*i+(bgra?2:0)]!=(expected>>24) ||
                        bytes[4*i+1]!=((expected>>16)&255) || bytes[4*i+(bgra?0:2)]!=((expected>>8)&255);
                }
            }
            const auto levels=std::count(redLevels.begin(),redLevels.end(),true);
            std::printf("flatPixels=%zu redLevels=%d flatErrors=%zu ",flatPixels,int(levels),flatErrors);
            if (flatErrors || (objects.size()==8 && levels<2)) {
                SDL_UnmapGPUTransferBuffer(gpu,download);
                return SDL_SetError("Flat wall attenuation mismatch");
            }
        }
        SDL_UnmapGPUTransferBuffer(gpu,download);
        if (spriteMode && !checkSpriteDepth(download, view, buffers, effectMode ? clean : cpu)) return false;
        std::printf("diff=%zu/%zu coverage=%zu maxRGB=%d UV=%zu shade=%zu planeUV=%zu wraps=%zu maxBoundary=%.7f\n",differences,cpu.size(),coverage,worst,uv,shade,planeUV,seams,maxBoundaryDistance);
        if(effectMode) {
            std::printf("painted=%zu oracleErrors=%zu inheritedOrRounding=%zu paintBad=%zu\n",paintPixels,oracleErrors,roundoff,paintBad);
            if(!paintPixels || oracleErrors) return SDL_SetError("Paint differs from CPU on identical background");
        }
        return (!coverage && differences == uv+shade+planeUV+roundoff && differences-roundoff <= cpu.size()/10000) || SDL_SetError("Scene comparison outside tolerance");
    }

    bool checkUpdates() {
        paint.clear();
        fixture.reset(5);
        auto mark=fixture.marks[2];
        fixture.marks.assign(1,mark);
        const auto record=[&]() {
            if(!prepare()) return false;
            auto* cmd=SDL_AcquireGPUCommandBuffer(gpu);
            if(!cmd) return false;
            if(!paint.upload(cmd)) {SDL_CancelGPUCommandBuffer(cmd);return false;}
            return completed(cmd);
        };
        if(!record() || paint.stats().tileBytes!=sizeof(Uint32)*2*32*32) return SDL_SetError("Initial tile upload failed");
        ++mark.stain->revision;
        if(!record() || paint.stats().tileBytes || paint.stats().frameBytes) return SDL_SetError("Unchanged tile uploaded");
        mark.stain->texels[16*32+16].coverage^=83;
        ++mark.stain->revision;
        if(!record() || paint.stats().tileBytes!=8) return SDL_SetError("Single texel update failed");
        fixture.palette[1].opacity^=63;
        if(!record() || paint.stats().paletteBytes!=8 || paint.stats().tileBytes) return SDL_SetError("Palette-only update failed");
        fixture.marks[0].point.x+=4;
        if(!record() || paint.stats().tileBytes || !paint.stats().frameBytes) return SDL_SetError("Pose-only update failed");
        fixture.marks[0].surface=effects::Surface::Wall;
        fixture.marks[0].normal={1,0,0};
        if(!record() || paint.stats().visible) return SDL_SetError("Reverse wall face visible");
        paint.clear();
        fixture.reset(50,false,true);
        return true;
    }

    bool benchmark(gpu::Device& device,bool profile,bool heavy) {
        auto color = image(gpu, format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height);
        if(!color) return false;
        bool ok=true;
        for(int count:{0,50,150,500,1000}) for(int mode=0;mode<5 && ok;++mode) {
            if(mode>=3 && (count!=1000 || (!heavy && !profile))) continue;
            if(heavy && mode<3) continue;
            fixture.burstCount=mode==3?64:mode==4?128:16;
            paint.clear();fixture.reset(count,mode==0);
            std::vector<double> sim,prep,up,draw,overall,dirty;
            std::size_t peakBytes=0,peakSpriteBytes=0,stableTransfers=0,activeParticles=0,visible=0;
            std::vector<double> paintUpload,presented,bakes,effectPreparation;
            for(int i=profile?-1:-8;i<(profile?8:128) && ok;++i) {
                Uint64 a=SDL_GetTicksNS();
                fixture.simulate(mode>=2);
                Uint64 b=SDL_GetTicksNS();
                fixture.gather(objects);
                double gather=(SDL_GetTicksNS()-b)/1e6;
                if(!prepare()) {ok=false;break;}

                auto* cmd=SDL_AcquireGPUCommandBuffer(gpu);
                if(!cmd) {ok=false;break;}
                Uint64 u=SDL_GetTicksNS();
                if(profile) {
                    if(!walls.upload(cmd) || !sprites.upload(cmd)) {SDL_CancelGPUCommandBuffer(cmd);ok=false;break;}
                    if(!completed(cmd)) {ok=false;break;}
                    cmd=SDL_AcquireGPUCommandBuffer(gpu);
                    if(!cmd) {ok=false;break;}
                    if(!paint.upload(cmd)) {SDL_CancelGPUCommandBuffer(cmd);ok=false;break;}
                    auto st=paint.stats();
                    if(st.tileBytes+st.frameBytes+st.paletteBytes) {
                        if(!completed(cmd)) {ok=false;break;}
                    } else SDL_CancelGPUCommandBuffer(cmd);
                    cmd=SDL_AcquireGPUCommandBuffer(gpu);
                    if(!cmd) {ok=false;break;}
                    std::printf("TRACE %d %d %d %d %zu\n",width,count,mode,i,st.tileBytes+st.paletteBytes+st.frameBytes);
                } else if(!upload(cmd)) {SDL_CancelGPUCommandBuffer(cmd);ok=false;break;}
                Uint64 v=SDL_GetTicksNS();
                if(!render(cmd,color.get())) { SDL_CancelGPUCommandBuffer(cmd); ok=false; break; }
                if(!completed(cmd)) {ok=false;break;}
                Uint64 end=SDL_GetTicksNS();
                if(i>=0) {
                    const auto st=paint.stats();
                    peakSpriteBytes=std::max(peakSpriteBytes,sprites.deviceBytes());
                    bakes.push_back(st.paintUpdateNS/1e6);
                    effectPreparation.push_back(gather+spritePrep+effectPrep-st.paintUpdateNS/1e6);
                    paintUpload.push_back(effectUpload);sim.push_back((b-a)/1e6);prep.push_back(effectPrep);up.push_back((v-u)/1e6);
                    draw.push_back((end-v)/1e6);overall.push_back((end-a)/1e6);dirty.push_back(st.tileBytes);
                    peakBytes=std::max(peakBytes,st.deviceBytes);
                    activeParticles=std::max(activeParticles,fixture.simulation.particles().size());
                    visible=std::max(visible,st.visible);
                    stableTransfers+=mode<2 && st.tileBytes!=0;
                }

            }
            if(!ok) break;
            auto quant=[](std::vector<double>& values,double p) {
                std::sort(values.begin(),values.end());
                return values[std::size_t(std::ceil(p*values.size()))-1];
            };
            if(profile) continue;
            fp::SceneStyle style{};
            fp::SpriteLayer layer{&bank,&objects};
            style.layers=&layer;style.layerCount=1;
            style.wallMaterial=Scene::sample;style.wallContext=&scene;
            style.ceilingColor=style.floorColor=255;
            style.planes=&scene.planeBank;style.planeRepeat=Scene::repeat;
            style.decals=&fixture.marks;style.decalMaterials=fixture.palette.data();style.decalMaterialCount=fixture.palette.size();
            fp::RenderWorkers workers(8);
            fp::RenderBuffers buffers;
            std::vector<Uint32> pixels;
            std::vector<double> cpu8;
            for(int i=-1;i<8;++i) {
                auto start=SDL_GetTicksNS();
                if(!workers.render(scene.view(width,height,phase),style,pixels,buffers)) {ok=false;break;}
                if(i>=0) cpu8.push_back((SDL_GetTicksNS()-start)/1e6);
            }
            if(!ok) break;
            auto last=SDL_GetTicksNS();
            for(int i=-8;i<128 && ok;++i) {
                fixture.step(mode>=2,objects);
                Uint32 w{},h{};
                ok=device.present(Demo::frame,this,w,h) && good && w==Uint32(width) && h==Uint32(height);
                auto end=SDL_GetTicksNS();
                if(i>=0) presented.push_back((end-last)/1e6);
                last=end;
            }
            if(!ok) break;
            std::printf("BENCH %d %d %d %d %zu %zu %.4f %.4f %.4f %.4f %.4f %.4f %.4f %zu %.0f %zu %.4f %.4f %.4f %.4f %.4f %zu %.4f %.4f %.4f\n",
                width,height,count,mode,visible,activeParticles,quant(sim,.5),quant(prep,.5),quant(up,.5),
                quant(draw,.5),quant(overall,.5),quant(overall,.95),quant(overall,.99),peakBytes,quant(dirty,1),stableTransfers,quant(paintUpload,.5),quant(cpu8,.5),
                quant(presented,.5),quant(presented,.95),quant(presented,.99),peakSpriteBytes,quant(effectPreparation,.5),quant(bakes,.99),quant(sim,.99));
            if(stableTransfers) ok=SDL_SetError("Stable paint uploaded texels");
        }
        return ok;
    }

    bool capture(SDL_GPUTexture* texture,SDL_GPUTransferBuffer* download,std::vector<Uint32>& pixels) {
        auto* cmd=SDL_AcquireGPUCommandBuffer(gpu);
        if (!cmd) return false;
        if (!downloadTarget(cmd, texture, download)) return false;
        pixels.resize(std::size_t(width) * height);
        const auto* data = static_cast<const Uint32*>(SDL_MapGPUTransferBuffer(gpu, download, false));
        if (!data) return false;
        std::copy_n(data, pixels.size(), pixels.data());
        SDL_UnmapGPUTransferBuffer(gpu,download);
        return true;
    }

    bool verifyFish(SDL_GPUTexture* output,SDL_GPUTransferBuffer* download,const std::vector<Uint32>& cpuScene) {
        if (!prepare()) return false;
        auto* cmd=SDL_AcquireGPUCommandBuffer(gpu);
        if (!cmd) return false;
        if (!upload(cmd)) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        if(!render(cmd,output)) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        if (!completed(cmd)) return false;
        std::vector<Uint32> base,actual;
        if (!capture(output,download,base)) return false;
        for (auto settings : {FisheyeEffect::Settings{1,0},{1,0.2},{1.17,0.625},{0.8,1}}) {
            auto configureStart=SDL_GetTicksNS();
            if (!post.prepare(format,width,height,settings)) return false;
            double configureMs=(SDL_GetTicksNS()-configureStart)/1e6;
            auto* target=post.sceneTarget(output);
            if ((target==output)!=(settings.strength==0)) return SDL_SetError("Incorrect fisheye bypass");
            std::vector<double> total,isolated,direct;
            for (int i=-2;i<16;++i) {
                auto* draw=SDL_AcquireGPUCommandBuffer(gpu);
                if (!draw) return false;
                auto start=SDL_GetTicksNS();
                if(!render(draw,target) || !post.tryComposite(draw,output)) { SDL_CancelGPUCommandBuffer(draw); return false; }
                if (!completed(draw)) return false;
                if(i>=0) total.push_back((SDL_GetTicksNS()-start)/1e6);
                if (settings.strength==0) {
                    auto* original=SDL_AcquireGPUCommandBuffer(gpu);
                    if (!original) return false;
                    start=SDL_GetTicksNS();
                    if(!render(original,output)) { SDL_CancelGPUCommandBuffer(original); return false; }
                    if (!completed(original)) return false;
                    if(i>=0) direct.push_back((SDL_GetTicksNS()-start)/1e6);
                } else {
                    auto* warp=SDL_AcquireGPUCommandBuffer(gpu);
                    if (!warp) return false;
                    start=SDL_GetTicksNS();
                    if(!post.tryComposite(warp,output)) { SDL_CancelGPUCommandBuffer(warp); return false; }
                    if (!completed(warp)) return false;
                    if(i>=0) isolated.push_back((SDL_GetTicksNS()-start)/1e6);
                }
            }
            if (!capture(output,download,actual)) return false;
            auto expected=base;
            FisheyeEffect reference(settings);
            if (!reference.apply(expected,width,height)) return false;
            std::size_t errors=0;
            for(std::size_t i=0;i<actual.size();++i) errors+=actual[i]!=expected[i];
            auto fullCpu=cpuScene;
            if (!reference.apply(fullCpu,width,height)) return false;
            std::size_t fullDifferences=0;
            const bool bgra=format==SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
            for(std::size_t i=0;i<actual.size();++i) {
                const auto* rgba=reinterpret_cast<const Uint8*>(&actual[i]);
                fullDifferences += readOpaque(rgba, bgra) != fullCpu[i];
            }
            std::printf("FISH_SCENE %dx%d strength=%g full_diff=%zu configure_ms=%.4f\n",
                        width,height,settings.strength,fullDifferences,configureMs);
            std::vector<double> cpuTime;
            first_person::RenderWorkers pool(8);
            for (int i=-2;i<16;++i) {
                auto start=SDL_GetTicksNS();
                if (!pool.applyFisheye(reference,expected,width,height)) return false;
                if(i>=0) cpuTime.push_back((SDL_GetTicksNS()-start)/1e6);
            }
            std::sort(cpuTime.begin(),cpuTime.end());
            std::sort(direct.begin(),direct.end());
            std::sort(total.begin(),total.end());
            std::sort(isolated.begin(),isolated.end());
            std::printf("FISH %dx%d aspect=%g strength=%g errors=%zu draw_ms=%.4f post_ms=%.4f cpu8_ms=%.4f direct_ms=%.4f\n",
                width,height,settings.pixelAspect,settings.strength,errors,total[8],isolated.empty()?0:isolated[8],cpuTime[8],direct.empty()?0:direct[8]);
            if (errors) return SDL_SetError("Fisheye sample mismatch");
        }
        // Each texel identifies its source, including where the scene is flat.
        for (auto settings : {FisheyeEffect::Settings{1,0.2},{1.17,0.625},{0.8,1}}) {
            if (!checkFishCoordinates(output,download,settings)) return false;
        }
        return true;
    }

    bool checkFishCoordinates(SDL_GPUTexture* output,SDL_GPUTransferBuffer* download,FisheyeEffect::Settings settings) {
        if (!post.prepare(format,width,height,settings)) return false;
        std::vector<Uint32> expected(std::size_t(width)*height);
        for(std::size_t i=0;i<expected.size();++i) expected[i]=Uint32(i)|0xff000000u;
        if (!vortex::gpu::uploadRgba(gpu,post.sceneTarget(output),reinterpret_cast<const Uint8*>(expected.data()),width,height)) return false;
        auto* cmd=SDL_AcquireGPUCommandBuffer(gpu);
        if (!cmd) return false;
        if(!post.tryComposite(cmd,output)) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        if (!completed(cmd)) return false;
        std::vector<Uint32> actual;
        FisheyeEffect reference(settings);
        if (!reference.apply(expected,width,height) || !capture(output,download,actual)) return false;
        auto mismatch=std::mismatch(expected.begin(),expected.end(),actual.begin());
        if (mismatch.first != expected.end())
            return SDL_SetError("Fisheye coordinate mismatch at %zu: %" PRIu32 " vs %" PRIu32,
                                std::size_t(mismatch.first - expected.begin()), *mismatch.first, *mismatch.second);
        return true;
    }
    bool verify() {
        auto color = image(gpu, format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height);
        if (!color) return false;
        auto download = readbackBuffer(gpu, width, height);
        if (!download) return false;
        bool ok = true;
        std::array<double,3> elapsed{};
        for (int i=0;ok && i<=8;++i) {
            auto start = SDL_GetTicksNS();
            ok = prepare();
            auto prepared = SDL_GetTicksNS();
            auto* upload = SDL_AcquireGPUCommandBuffer(gpu);
            if (!upload) { ok=false; break; }
            if (!ok || !this->upload(upload)) { SDL_CancelGPUCommandBuffer(upload); ok=false; break; }
            ok = completed(upload);
            auto copied = SDL_GetTicksNS();
            if (!ok) break;
            auto* draw = SDL_AcquireGPUCommandBuffer(gpu);
            if (!draw) { ok=false; break; }
            if(!render(draw,color.get())) { SDL_CancelGPUCommandBuffer(draw); ok=false; break; }
            ok = completed(draw);
            auto ended = SDL_GetTicksNS();
            if (i) {
                elapsed[0] += prepared-start;
                elapsed[1] += copied-prepared;
                elapsed[2] += ended-copied;
            }
        }
        if (ok) {
            if (spriteMode) std::printf("sprites=%zu spriteBytes=%zu ",objects.size(),sprites.uploadBytes());
            std::printf("%dx%d bytes=%zu prep/upload/draw ms %.4f %.4f %.4f ",width,height,walls.uploadBytes(),
                elapsed[0]/8e6,elapsed[1]/8e6,elapsed[2]/8e6);
            std::vector<Uint32> cpuScene;
            ok = check(color.get(), download.get(), fishMode ? &cpuScene : nullptr);
            if(ok && fishMode) ok=verifyFish(color.get(), download.get(), cpuScene);
        }
        return ok;
    }
};
}

bool runWalls(SDL_Window* window, const char* driver, DemoMode mode) {
    const bool verify = mode.verify();
    const bool bench = mode.benchmark();
    const bool profile = mode.action == DemoAction::profile;
    const bool heavy = mode.action == DemoAction::heavy;
    const bool planeMode = mode.scene >= DemoScene::planes;
    const bool spriteMode = mode.scene >= DemoScene::sprites;
    const bool effectMode = mode.scene >= DemoScene::effects;
    const bool fisheye = mode.scene == DemoScene::fisheye;

    vortex::gpu::Device device;
    if (!device.open(window, demoShaderFormats, driver)) return false;
    if(bench && !profile) {
        bool immediate=SDL_WindowSupportsGPUPresentMode(device.handle(),window,SDL_GPU_PRESENTMODE_IMMEDIATE);
        if(immediate && !SDL_SetGPUSwapchainParameters(device.handle(),window,SDL_GPU_SWAPCHAINCOMPOSITION_SDR,SDL_GPU_PRESENTMODE_IMMEDIATE)) return false;
        std::printf("Presentation %s\n",immediate?"immediate":"vsync");
    }
    Demo demo{device.handle(), SDL_GetGPUSwapchainTextureFormat(device.handle(),window)};
    demo.scene.lightingDemo = mode.scene >= DemoScene::materials;
    demo.effectMode=effectMode;
    demo.fishMode=fisheye;
    demo.spriteMode=spriteMode;
    demo.scene.planesEnabled = planeMode;
    if (planeMode) demo.scene.materials(false,verify);
    if (!demo.init()) return false;
    constexpr int sizes[][2] = {{1920,1080},{2560,1440},{3840,2160},{997,701}};
    int index=0;
    auto deadline = SDL_GetTicks()+5000;
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                return !verify || SDL_SetError("Verification interrupted");
        }
        if (verify && !bench && index == 3 && !effectMode) {
            demo.scene.attenuation = {0.4, 350};
            demo.scene.spriteReferenceHeight = 240;
        }
        demo.phase = verify ? 0.41+index*0.32 : SDL_GetTicks()*0.0007;
        bool flat = verify ? index%2!=0 : (SDL_GetTicks()/4000)%2!=0;
        if (planeMode && flat != demo.scene.flatFloor) demo.scene.materials(flat,verify);
        if(effectMode && !verify) {demo.fixture.door=demo.scene.door=9*std::sin(demo.phase);demo.fixture.step(true,demo.objects);}
        Uint32 w{},h{};
        if (!device.present(Demo::frame,&demo,w,h) || !demo.good) return false;
        if (!verify) continue;
        if (w == Uint32(sizes[index][0]) && h == Uint32(sizes[index][1])) {
            if(bench) {
                if(!demo.benchmark(device,profile,heavy)) return false;
                if(index==2) return true;
            } else if(effectMode) {
                if(index==0 && !demo.checkUpdates()) return false;
                demo.scene.reverse=index==2;
                demo.fixture.door=demo.scene.door=index*3.25;
                for(int t=0;t<18;++t) demo.fixture.step(true,demo.objects);
                demo.fixture.palette[0].opacity=Uint8(94+index*33);
                if(!demo.verify()) return false;
            } else if (spriteMode) {
                for (int count : {8,32,128}) {
                    demo.populate(count);
                    if (index == 3 && !demo.objects.empty()) demo.objects.front().maxProjectedPixels = 6;
                    if (!demo.verify()) return false;
                }
            } else if (!demo.verify()) return false;
            if (++index == 4) {
                if (!fisheye) return true;
                for (auto extent : {std::array<int,2>{5,3},{181,397},{511,113}}) {
                    const auto [width,height]=extent;
                    if (!demo.resize(width,height)) return false;
                    auto out = image(demo.gpu, demo.format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height);
                    auto download = readbackBuffer(demo.gpu, width, height);
                    if (!out || !download) return false;
                    for (double strength : {0.625-1e-12, 0.625, 0.625+1e-12, 1.0})
                        if (!demo.checkFishCoordinates(out.get(), download.get(), {1, strength})) return false;
                }
                return true;
            }
            if (!SDL_SetWindowSize(window,sizes[index][0],sizes[index][1])) return false;
            deadline = SDL_GetTicks()+5000;
        } else if (SDL_GetTicks()>deadline) return SDL_SetError("Swapchain resize timed out");
    }
}
