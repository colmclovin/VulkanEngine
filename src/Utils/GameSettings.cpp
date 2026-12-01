// GameSettings.cpp
#include "GameSettings.h"
#include <fstream>
#include <iostream>

namespace glm {
	void to_json(nlohmann::json& j, const glm::vec4& v) {
		j = nlohmann::json{ v.x, v.y, v.z, v.w };
	}
	void from_json(const nlohmann::json& j, glm::vec4& v) {
		v.x = j.at(0).get<float>();
		v.y = j.at(1).get<float>();
		v.z = j.at(2).get<float>();
		v.w = j.at(3).get<float>();
	}
}

void GraphicsSettings::ApplyPreset(int p) {
	preset = p;
	switch (p) {
	case Low:    treeDetailDistance = 25.0f;  treeDrawDistance = 450.0f; treeShadows = ShadowsLow;    shadowDistance = 150.0f; renderScale = 0.70f; break;
	case Medium: treeDetailDistance = 45.0f;  treeDrawDistance = 0.0f;   treeShadows = ShadowsLow;    shadowDistance = 300.0f; renderScale = 0.85f; break;
	case High:   treeDetailDistance = 70.0f;  treeDrawDistance = 0.0f;   treeShadows = ShadowsMedium; shadowDistance = 500.0f; renderScale = 1.0f;  break;
	case Ultra:  treeDetailDistance = 140.0f; treeDrawDistance = 0.0f;   treeShadows = ShadowsHigh;   shadowDistance = 500.0f; renderScale = 1.0f;  break;
	default: break;   // Custom: keep whatever the sliders say
	}
}

void GameSettings::SaveToFile(const std::string& path) const {
	nlohmann::json j;
	j["freeFlyMoveSpeed"] = freeFlyMoveSpeed;
	j["freeFlyFastMoveSpeed"] = freeFlyFastMoveSpeed;
	j["freeFlySensitivity"] = freeFlySensitivity;
	j["isoRotateSpeed"] = isoRotateSpeed;
	j["isoDistance"] = isoDistance;
	j["isoPitch"] = isoPitch;
	j["isoZoomSpeed"] = isoZoomSpeed;
	j["playerMoveSpeed"] = playerMoveSpeed;
	j["playerRunSpeed"] = playerRunSpeed;
	j["isoPanSpeed"] = isoPanSpeed;
	j["isoPanRunSpeed"] = isoPanRunSpeed;
	j["terrain"] = terrain;   // uses the macro-generated conversion
	j["wireframeMode"] = wireframeMode;
	j["clearColor"] = clearColor;
	j["MasterVolume"] = masterVolume;
	j["MusicVolume"] = musicVolume;
	j["SFXVolume"] = sfxVolume;
	j["graphics"] = {
		{ "preset", graphics.preset },
		{ "treeDetailDistance", graphics.treeDetailDistance },
		{ "treeDrawDistance", graphics.treeDrawDistance },
		{ "treeShadows", graphics.treeShadows },
		{ "shadowDistance", graphics.shadowDistance },
		{ "renderScale", graphics.renderScale },
	};

	std::ofstream file(path);
	if (!file.is_open()) {
		std::cerr << "Failed to open settings file for writing: " << path << std::endl;
		return;
	}
	file << j.dump(4);   // pretty-print with 4-space indent
	std::cout << "Settings saved to " << path << std::endl;
}

GameSettings GameSettings::LoadFromFile(const std::string& path) {
	GameSettings settings;   // defaults

	std::ifstream file(path);
	if (!file.is_open()) {
		std::cout << "No settings file found at " << path << ", creating one with defaults." << std::endl;
		settings.SaveToFile(path);   // NEW — write defaults out so the file exists next run
		return settings;
	}

	try {
		nlohmann::json j;
		file >> j;

		settings.freeFlyMoveSpeed = j.value("freeFlyMoveSpeed", settings.freeFlyMoveSpeed);
		settings.freeFlyFastMoveSpeed = j.value("freeFlyFastMoveSpeed", settings.freeFlyFastMoveSpeed);
		settings.freeFlySensitivity = j.value("freeFlySensitivity", settings.freeFlySensitivity);
		settings.isoRotateSpeed = j.value("isoRotateSpeed", settings.isoRotateSpeed);
		settings.isoDistance = j.value("isoDistance", settings.isoDistance);
		settings.isoPitch = j.value("isoPitch", settings.isoPitch);
		settings.isoZoomSpeed = j.value("isoZoomSpeed", settings.isoZoomSpeed);
		settings.playerMoveSpeed = j.value("playerMoveSpeed", settings.playerMoveSpeed);
		settings.playerRunSpeed = j.value("playerRunSpeed", settings.playerRunSpeed);
		settings.isoPanSpeed = j.value("isoPanSpeed", settings.isoPanSpeed);
		settings.isoPanRunSpeed = j.value("isoPanRunSpeed", settings.isoPanRunSpeed);
		settings.masterVolume = j.value("MasterVolume", settings.masterVolume);
		settings.musicVolume = j.value("MusicVolume", settings.musicVolume);
		settings.sfxVolume = j.value("SFXVolume", settings.sfxVolume);
		if (j.contains("terrain")) settings.terrain = j.at("terrain").get<TerrainSettings>();
		settings.wireframeMode = j.value("wireframeMode", settings.wireframeMode);
		if (j.contains("clearColor")) settings.clearColor = j.at("clearColor").get<glm::vec4>();
		if (j.contains("graphics")) {
			const auto &g = j.at("graphics");
			GraphicsSettings &gs = settings.graphics;
			gs.preset = g.value("preset", gs.preset);
			gs.treeDetailDistance = g.value("treeDetailDistance", gs.treeDetailDistance);
			gs.treeDrawDistance = g.value("treeDrawDistance", gs.treeDrawDistance);
			gs.treeShadows = g.value("treeShadows", gs.treeShadows);
			gs.shadowDistance = g.value("shadowDistance", gs.shadowDistance);
			gs.renderScale = g.value("renderScale", gs.renderScale);
		}

		std::cout << "Settings loaded from " << path << std::endl;
	}
	catch (const std::exception& e) {
		std::cerr << "Failed to parse settings file: " << e.what() << ". Using defaults." << std::endl;
		return GameSettings{};
	}

	return settings;
}
