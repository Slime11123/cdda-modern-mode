#pragma once
#ifndef CATA_SRC_CRASH_H
#define CATA_SRC_CRASH_H

// Initialize crash handlers for windows
void init_crash_handlers();

// Literal stage names only. Keep a copy of the current location per thread,
// without holding references to game objects while handling a fault.
struct crash_stage {
    const char *label;
    int x;
    int y;
    int z;
};

class scoped_crash_stage
{
    public:
        scoped_crash_stage( const char *label, int x, int y, int z ) :
            previous( current ) {
            current = { label, x, y, z };
        }
        ~scoped_crash_stage() {
            current = previous;
        }
        inline static thread_local crash_stage current{};
    private:
        crash_stage previous;
};

#endif // CATA_SRC_CRASH_H
