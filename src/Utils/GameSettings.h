#pragma once
#include <glm/glm.hpp>
#include <json.hpp>
struct TerrainSettings {
	int gridWidth = 100;
	int gridDepth = 100;
	float cellSize = 1.0f;
	float heightScale = 5.0f;
	float noiseScale = 0.05f;
	int seed = 1337;
	NLOHMANN_DEFINE_TYPE_INTRUSIVE(TerrainSettings,
		gridWidth, gridDepth, cellSize, heightScale, noiseScale, seed)


};


// Performance/quality knobs, editable in the Options menu and saved to settings.json.
struct GraphicsSettings {
	enum Preset { Low = 0, Medium, High, Ultra, Custom };
	enum TreeShadows { ShadowsOff = 0, ShadowsLow, ShadowsMedium, ShadowsHigh };

	int preset = High;
	float treeDetailDistance = 70.0f;   // trees closer than this to the camera use the full model; cheaper LODs beyond
	float treeDrawDistance = 0.0f;      // trees farther than this from the view center are not drawn; 0 = unlimited
	int treeShadows = ShadowsMedium;    // Off / Low (far LOD only) / Medium (mid LOD or coarser) / High (same as trees)
	float shadowDistance = 500.0f;      // half-width of the area around the player that receives shadows
	float renderScale = 1.0f;           // 3D scene resolution as a fraction of the window (0.5 - 1.0); UI stays sharp

	// Overwrites the values above with the named preset (Custom leaves them alone)
	void ApplyPreset(int p);
};

struct GameSettings {
	float freeFlyMoveSpeed = 2.5f;
	float freeFlyFastMoveSpeed = 7.5f;
	float freeFlySensitivity = 0.1f;
	float isoRotateSpeed = 8.0f;
	float isoDistance = 20.0f;
	float isoPitch = 45.0f;
	float isoZoomSpeed = 1.0f;
	float playerMoveSpeed = 5.0f;
	float playerRunSpeed = 10.0f;
	float isoPanSpeed = 5.0f;
	float isoPanRunSpeed = 10.0f;
	TerrainSettings terrain;
	bool wireframeMode = false;
	glm::vec4 clearColor = glm::vec4(0.1f, 0.1f, 0.1f, 1.0f);
	float masterVolume = 1.0f;
	float musicVolume = 0.5f;
	float sfxVolume = 0.5f;
	bool showBoundsDebug = false;
	bool showGridDebug = false;
	bool infiniteItems = false;   // testing: player inventory holds a full stack of every item, refilled every frame
	GraphicsSettings graphics;

	void SaveToFile(const std::string& path) const;
	static GameSettings LoadFromFile(const std::string& path);
};
