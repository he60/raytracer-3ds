// Draws the inside of a room: walls, boxes, balls and laser beams, with reflections.
// The sun and the sky shine through a glass roof. Shadows, mirrors and glass are all traced.
#pragma once
#include "tracer.h"

constexpr int kRoomBoxes = 16, kRoomBalls = 16, kRoomBeams = 32, kRoomLights = 6;

struct RoomBox {
    enum Kind : uint8_t { Plain, Mirror }; // Mirror: a laser cube, mirrors in a frame, with a lens in front
    V center, half;
    V color;
    float shine = 0;            // Plain: how much it mirrors
    float glow = 0;             // Plain: light of its own. Mirror: brightness of the frame
    float turnCos = 1, turnSin = 0; // turn around the vertical axis; the front is -z when not turned
    Kind kind = Plain;
    bool shadow = true;
    float reach = 0; // filled by finishRoom
};
struct RoomBall {
    V center, color;
    float radius, mirror, glow;
    bool glass;
};
struct RoomBeam {
    V from, direction, color;
    float length;
};
struct RoomLight { // tints what is around it
    V position, color;
};
// An opening in the wall at low.z.
struct RoomDoor {
    float x = 0, width = 1.5f, height = 2.2f;
    float open = 0; // 0..1, slides up
    V color;        // of the frame
};

struct RoomList { // things worth testing
    uint8_t boxes[kRoomBoxes], balls[kRoomBalls], beams[kRoomBeams];
    int boxCount = 0, ballCount = 0, beamCount = 0;
};

struct Room {
    V low, high; // corners; low.y is 0
    RoomBox boxes[kRoomBoxes];
    RoomBall balls[kRoomBalls];
    RoomBeam beams[kRoomBeams];
    RoomLight lights[kRoomLights];
    int boxCount = 0, ballCount = 0, beamCount = 0, lightCount = 0;
    RoomDoor door;
    V sun = {0.356f, 0.814f, 0.458f}, sunColor = {1, 0.93f, 0.8f}; // direction to it, length 1
    V skyLow = {0.72f, 0.83f, 0.95f}, skyHigh = {0.2f, 0.42f, 0.85f};
    // Filled by finishRoom:
    RoomList all;
    RoomList casters; // what throws a shadow worth tracing
};

// To call once everything is in place, before drawing.
void finishRoom(Room& room);

// The room as seen through one strip of the screen.
struct RoomView {
    void prepare(const Room& room, Worker& worker, const Camera& camera, int x0, int step, int coarse);
    V trace(V direction, int bounces, uint32_t& id) const;

private:
    struct Hit;
    const Room* room;
    Worker* worker;
    V eye;
    float pixel;  // size of a traced point at distance 1
    float coarse; // same for the widest spacing: anything thinner could be missed
    RoomList direct, mirrored; // seen directly, and by reflection in the floor

    V look(V o, V d, const RoomList& list, int depth, bool primary, uint32_t& id) const;
    V roof(V p, V d, float t) const;
    V wall(V p, V d, V inverse, float t, int axis, bool detailed, float& shine) const;
    V floor(V p, V d, float t, float down, int depth, bool primary) const;
    V box(const RoomBox& b, V p, V d, int axis, int depth, bool detailed, uint32_t& id) const;
    V ball(int index, V p, V d, int depth, bool detailed, uint32_t& id) const;
    float sunlight(V p, int skipBall, bool detailed) const;                   // 0..1, traced
    V light(V p, V n, float open, int skipBall, bool detailed) const;         // everything that reaches a surface
};
