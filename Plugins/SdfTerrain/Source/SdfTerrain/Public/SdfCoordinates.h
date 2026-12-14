#pragma once
#include <cstdint>

namespace SdfTerrain
{
    struct Point
    {
        double X, Y, Z;
    };

    constexpr Point PositionCm(Point Source)
    {
        return {100.0 * Source.X, 100.0 * Source.Z, 100.0 * Source.Y};
    }

    constexpr Point SourceBlocks(Point Centimetres)
    {
        return {Centimetres.X / 100.0, Centimetres.Z / 100.0, Centimetres.Y / 100.0};
    }

    constexpr Point Direction(Point Source)
    {
        return {Source.X, Source.Z, Source.Y};
    }

    template<int32_t Size>
    constexpr int64_t ChunkIndex(int64_t Block)
    {
        static_assert(Size > 0);
        return Block / Size - (Block % Size < 0);
    }

    struct Triangle
    {
        uint32_t A, B, C;
    };

    // Swapping Y and Z reverses the cross product.
    constexpr Triangle ReverseWinding(Triangle Face)
    {
        return {Face.A, Face.C, Face.B};
    }
}
