#pragma once
#ifndef CATA_SRC_MAPBUFFER_H
#define CATA_SRC_MAPBUFFER_H

#include <bitset>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <vector>

#include "coordinates.h"
#include "map_scale_constants.h"

class JsonArray;
class cata_path;
class submap;
class realtime_map_stream;

/**
 * Store, buffer, save and load the entire world map.
 */
class mapbuffer
{
    public:
        mapbuffer();
        ~mapbuffer();

        // Absolute, authoritative samples only. The stream never owns an
        // actor, a vehicle, a simulation map or a reference into a live save.
        struct travel_sample {
            std::uint64_t id;
            tripoint_abs_ms tile;
            double x;
            double y;
            bool driving;
            bool running;
            double kmh;
        };
        void prepare_travel( const std::vector<travel_sample> &players, double seconds );
        void stop_stream();
        std::unique_ptr<submap> fresh_submap();

        // A missing quad covers four submaps at this Z. Its proof
        // is local to a single synchronous load, including nested mapgen.
        class column_scope {
            public:
                column_scope( mapbuffer &owner, const tripoint_abs_omt &at );
                ~column_scope();
                column_scope( const column_scope & ) = delete;
                column_scope &operator=( const column_scope & ) = delete;
            private:
                friend class mapbuffer;
                mapbuffer &buffer;
                column_scope *previous;
                tripoint_abs_omt column;
                std::bitset<OVERMAP_LAYERS> absent;
        };

        /** Store all submaps in this instance into savefiles.
         * @param delete_after_save If true, the saved submaps are removed
         * from the mapbuffer (and deleted).
         **/
        void save( bool delete_after_save = false );

        /** Delete all buffered submaps. **/
        void clear();

        /** Delete all buffered submaps except those inside the reality bubble.
         *
         * This exists for the sake of the tests to reduce their memory
         * consumption; it's probably not sane to use in general gameplay.
         */
        void clear_outside_reality_bubble();

        /** Add a new submap to the buffer.
         *
         * @param p The absolute world position in submap coordinates.
         * Same as the ones in @ref lookup_submap.
         * @param sm The submap. If the submap has been added, the unique_ptr
         * is released (set to NULL).
         * @return true if the submap has been stored here. False if there
         * is already a submap with the specified coordinates. The submap
         * is not stored and the given unique_ptr retains ownsership.
         */
        bool add_submap( const tripoint_abs_sm &p, std::unique_ptr<submap> &sm );
        // Old overload that we should stop using, but it's complicated
        bool add_submap( const tripoint_abs_sm &p, submap *sm );

        /** Get a submap stored in this buffer.
         *
         * @param p The absolute world position in submap coordinates.
         * Same as the ones in @ref add_submap.
         * @return NULL if the submap is not in the mapbuffer
         * and could not be loaded. The mapbuffer takes care of the returned
         * submap object, don't delete it on your own.
         */
        submap *lookup_submap( const tripoint_abs_sm &p );
        const submap *find_loaded( const tripoint_abs_sm &p ) const;
        // Cheaper version of the above for when you only care about whether the
        // submap exists or not.
        bool submap_exists( const tripoint_abs_sm &p );
        // Cheaper version of the above for when you don't mind some false results
        bool submap_exists_approx( const tripoint_abs_sm &p );

    private:
        using submap_map_t = std::map<tripoint_abs_sm, std::unique_ptr<submap>>;

    public:
        inline submap_map_t::iterator begin() {
            return submaps.begin();
        }
        inline submap_map_t::iterator end() {
            return submaps.end();
        }

    private:
        // There's a very good reason this is private,
        // if not handled carefully, this can erase in-use submaps and crash the game.
        void remove_submap( const tripoint_abs_sm &addr );
        submap *unserialize_submaps( const tripoint_abs_sm &p );
        bool submap_file_exists( const tripoint_abs_sm &p );
        void deserialize( const JsonArray &ja );
        void save_quad(
            const cata_path &dirname, const cata_path &filename,
            const tripoint_abs_omt &om_addr, std::list<tripoint_abs_sm> &submaps_to_delete,
            bool delete_after_save );
        submap_map_t submaps; // NOLINT(cata-serialize)
        std::unique_ptr<realtime_map_stream> stream;
        column_scope *loading = nullptr;
};

extern mapbuffer MAPBUFFER;

#endif // CATA_SRC_MAPBUFFER_H
