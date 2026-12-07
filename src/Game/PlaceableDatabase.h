// PlaceableDatabase.h
#pragma once
#include "ItemDatabase.h"
#include <string>
#include <unordered_map>
#include <functional>
#include <glm/glm.hpp>
#include <vector>
#include "BuildingPorts.h"

struct PlaceableDef {
    std::string meshPath;      // model to load for the placed entity
    glm::vec3 scale = glm::vec3(1.0f);
    glm::vec3 footprintHalfExtents = glm::vec3(0.5f, 1.0f, 0.5f); // NEW — matches BoundsComponent sizing
	float maxHealth = 200.0f; // NEW — starting health for the placed entity
    std::vector<PortDef> ports;   // belt snap points (BuildingPorts::DefaultPortsFor)
    // extend later: machine behavior tag, footprint size for grid snapping, etc.
};

class PlaceableDatabase {
public:
    static void Init();
    static const PlaceableDef* TryGet(ItemId item);   // nullptr if item isn't placeable

private:
    static std::unordered_map<ItemId, PlaceableDef> s_Placeables;
};