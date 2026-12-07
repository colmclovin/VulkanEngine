#pragma once
#include <deque>
#include <unordered_map>
#include <vector>
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include "../Game/ItemDatabase.h"
#include "../World/PlacementGrid.h"

struct Frustum;

// Belts simulated as transport lines (the Factorio approach).
//
// Connected belt tiles are merged into lines. A line stores its items front-to-back, each as the GAP to the
// item ahead of it (the front item's gap is its distance to the line's end). Moving a line means shrinking one
// gap: every item behind it moves with it, so a tick costs O(1) per line instead of O(items). Each line also
// remembers how many front items are already bunched up against each other, so a backed-up belt costs nothing.
//
// Topology (which tiles form which lines, corners, side-loading, building ports) is rebuilt only when belts or
// buildings change; items are carried across a rebuild by parking them on their tiles' BeltComponents.
class BeltNetwork {
public:
    static constexpr float ITEM_SPACING = 0.25f;   // tiles between items (4 per tile)
    static constexpr float BELT_SPEED = 2.0f;      // tiles per second

    void Update(entt::registry &registry, const PlacementGrid &grid, float dt);
    void Clear() { *this = BeltNetwork{}; }

    // --- Inserters / player
    ItemId TryTakeFromTile(entt::registry &registry, entt::entity tile);   // the item on that tile nearest its exit
    bool TryInsertAtTile(entt::registry &registry, entt::entity tile, ItemId item);
    std::vector<ItemId> TakeAllOnTile(entt::entity tile);                  // when the tile is picked up

    // --- Saving: copy the items onto their tiles' BeltComponents (they stay in the lines too), then clear them
    void WriteItemsToComponents(entt::registry &registry) const;
    static void ClearComponentItems(entt::registry &registry);

    // --- Rendering
    struct ItemInstance {
        ItemId item;
        glm::vec3 position;
    };
    void CollectVisibleItems(const Frustum &frustum, std::vector<ItemInstance> &out) const;

    // --- Inspection
    struct TileInfo {
        int lineIndex = -1;
        int lineLength = 0;
        int itemsOnLine = 0;
        int itemsOnTile = 0;
        bool compressed = false;
        const char *sink = "none";
    };
    bool GetTileInfo(entt::entity tile, TileInfo &out) const;
    size_t LineCount() const { return m_Lines.size(); }
    size_t ItemCount() const;

private:
    struct Tile {
        entt::entity entity;
        GridCoord cell;
        glm::ivec2 in, out;   // travel direction entering / leaving (different on a corner)
        glm::vec3 center;
    };
    struct Item {
        ItemId item;
        float gap;   // distance to the item ahead (front item: to the end of the line)
    };
    enum class Sink : uint8_t { None, Belt, Machine, Loop };
    struct Line {
        std::vector<Tile> tiles;     // tail (start) to head (end)
        std::deque<Item> items;      // front (nearest the end) first
        float totalGap = 0.0f;       // distance from the end to the last item
        size_t compressed = 0;       // leading items already at minimum spacing (they can't move)
        uint32_t version = 0;        // bumps whenever items move, leave or arrive
        Sink sink = Sink::None;
        int sinkLine = -1;           // Belt: line the front item side-loads into ...
        float sinkDistance = 0.0f;   // ... at this distance from that line's end
        entt::entity sinkMachine = entt::null;
        uint32_t sinkTriedVersion = ~0u;   // skip retrying a full target until it changes
        glm::vec3 boundsCenter{ 0.0f };
        float boundsRadius = 0.0f;
    };
    struct OutputLink {
        entt::entity machine;
        int line;
        float distance;   // where on the line items are put (center of the tile at the port)
        uint32_t triedVersion = ~0u;
    };

    size_t Fingerprint(entt::registry &registry) const;
    void Rebuild(entt::registry &registry, const PlacementGrid &grid);
    void ParkItemsOnTiles(entt::registry &registry) const;   // lines -> BeltComponent::items
    void LoadItemsFromTiles(entt::registry &registry, Line &line);

    static void Advance(Line &line, float distance);
    static bool CanInsert(const Line &line, float distance, size_t *index = nullptr);
    static void Insert(Line &line, float distance, size_t index, ItemId item);
    static void RemoveAt(Line &line, size_t index);
    static glm::vec3 PointOnTile(const Tile &tile, float t);   // t: 0 = entry edge, 1 = exit edge
    glm::vec3 ItemPosition(const Line &line, float distanceFromEnd) const;
    bool FindTile(entt::entity tile, int &line, int &index) const;

    std::vector<Line> m_Lines;
    std::vector<OutputLink> m_Outputs;
    std::unordered_map<entt::entity, std::pair<int, int>> m_TileLookup;   // tile entity -> (line, index in line)
    size_t m_Fingerprint = 0;
    bool m_Built = false;
};
