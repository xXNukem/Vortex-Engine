// Included only in audit builds, inside vortex::decals. All draws target scratch buffers.
static void replayFrozen(const first_person::View& original, const std::vector<effects::Decal>& decals,
                         const Material* materials,std::size_t materialCount,
                         const std::vector<std::uint32_t>& background,
                         const std::vector<double>& liveDepth,const std::vector<std::pair<int,int>>& liveCoverage,
                         detail::WorkerPool* pool)
{
    std::array<std::vector<effects::Decal>,2> subsets;
    for (const auto& d:decals) subsets[d.surface==effects::Surface::Wall?0:1].push_back(d);
    for (int divisor:{1,2,6}) {
        auto view=original;
        auto& p=view.projection;
        p.width/=divisor; p.height/=divisor;
        if(p.width<=0 || p.height<=0) continue;
        p.focal/=divisor; view.planeAndSpriteFocal/=divisor;
        std::vector<std::uint32_t> base(std::size_t(p.width)*p.height,0x405060ffu);
        std::vector<double> depth(p.width,std::numeric_limits<double>::infinity());
        std::vector<std::pair<int,int>> coverage(p.width,{p.height,0});
        struct Columns {
            int w,h;
            decltype(base)& pixels;
            decltype(depth)& distances;
            decltype(coverage)& rows;
        } columns{p.width,p.height,base,depth,coverage};
        const auto collect=[](void* context,int x,const RayHit& hit,const ProjectedColumn& wall) {
            auto& out=*static_cast<Columns*>(context);
            out.distances[x]=hit.distance;
            out.rows[x]=rasterizeWallColumn(out.pixels,out.w,out.h,x,hit.distance,wall,nullptr,0,{});
            return true;
        };
        first_person::visitWallColumns(view,collect,&columns);
        if(divisor==1) {
            if(depth!=liveDepth || coverage!=liveCoverage) {
                std::fprintf(stderr,"DECAL AUDIT frozen ray mismatch\n");
                return;
            }
            base=background;
        }
        auto reference=base, counted=base;
        std::array<double,3> times{};
        runPass<false>(view,decals,materials,materialCount,reference,depth,coverage,pool,nullptr,&times);
        audit::Capture capture(p.width,p.height);
        runPass<true>(view,decals,materials,materialCount,counted,depth,coverage,pool,&capture,&times);
        std::fprintf(stderr,"DECAL AUDIT %dx%d tiles=%zu equal=%d\n",p.width,p.height,decals.size(),counted==reference);
        for(unsigned g=0;g<2;++g) {
            audit::Counts sum{};
            for(const auto& band:capture.bands) {
                const auto& c=band[g];
                sum.planeEdgeEmpty+=c.planeEdgeEmpty; sum.planeInnerEmpty+=c.planeInnerEmpty;
                sum.planeInkRuns+=c.planeInkRuns;
                sum.box+=c.box; sum.visits+=c.visits; sum.depth+=c.depth; sum.coverage+=c.coverage;
                sum.transparent+=c.transparent; sum.blended+=c.blended; sum.emptyRuns+=c.emptyRuns;
                sum.repeatedVisits+=c.repeatedVisits; sum.multiVisited+=c.multiVisited;
                sum.repeatedBlends+=c.repeatedBlends; sum.multiBlended+=c.multiBlended;
            }
            if (g) std::fprintf(stderr,"DECAL ORACLE plane_edge_empty=%llu plane_inner_empty=%llu ink_runs=%llu\n",
                               sum.planeEdgeEmpty,sum.planeInnerEmpty,sum.planeInkRuns);
            std::fprintf(stderr,"DECAL WORK %s box=%llu visits=%llu coverage=%llu depth=%llu clip=%llu transparent=%llu blends=%llu empty_run=%llu repeated_visits=%llu multi_visited=%llu repeated_blends=%llu multi_blended=%llu\n",
                g?"plane":"wall",sum.box,sum.visits,sum.coverage,sum.depth,
                sum.box-sum.coverage-sum.depth-sum.transparent-sum.blended,sum.transparent,
                sum.blended,sum.emptyRuns,sum.repeatedVisits,sum.multiVisited,sum.repeatedBlends,sum.multiBlended);
        }
        for(const auto* marks:{&capture.visits,&capture.blends}) {
            const auto both=std::count_if(marks->begin(),marks->end(),[](unsigned flags){return (flags&5)==5;});
            std::fprintf(stderr,"DECAL CROSS %s=%zu\n",marks==&capture.visits?"visited":"blended",std::size_t(both));
        }
        // Rotate order; each sample restores the background outside both timers.
        std::array<std::array<std::vector<double>,2>,3> samples;
        for(int repeat=0;repeat<34;++repeat) for(int j=0;j<3;++j) {
            const unsigned group=(repeat+j)%3;
            const auto& input=group==2?decals:subsets[group];
            counted=base; times={};
            runPass<false>(view,input,materials,materialCount,counted,depth,coverage,pool,nullptr,&times);
            if(repeat>=3) for(unsigned stage=0;stage<2;++stage) samples[group][stage].push_back(times[stage]);
        }
        std::array<std::vector<double>,2> critical;
        for(int repeat=0;repeat<31;++repeat) {
            counted=base;
            std::fill(capture.bandTimes.begin(),capture.bandTimes.end(),std::array<double,2>{});
            runPass<false,true>(view,decals,materials,materialCount,counted,depth,coverage,pool,&capture,&times);
            const auto slow=std::max_element(capture.bandTimes.begin(),capture.bandTimes.end(),
                [](const auto& a,const auto& b){return a[0]+a[1]<b[0]+b[1];});
            for(unsigned g=0;g<2;++g) critical[g].push_back((*slow)[g]);
        }
        for(auto& stage:critical) std::sort(stage.begin(),stage.end());
        std::fprintf(stderr,"DECAL BAND wall_ms=%.5f plane_ms=%.5f\n",critical[0][15],critical[1][15]);
        for(unsigned group=0;group<3;++group) {
            auto& t=samples[group];
            for(auto& stage:t) std::sort(stage.begin(),stage.end());
            std::fprintf(stderr,"DECAL TIME %s prep_ms=%.5f raster_ms=%.5f\n",
                group==2?"all":group==1?"plane":"wall",t[0][15],t[1][15]);
        }
    }
}
