#pragma once

#include "iggy.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <cstdint>

enum class IggySymbolType {
    Shape,
    Bitmap,
    Font,
    Text,
    Button,
    Sprite
};

struct IggyShapeRecord {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f; // Coordinates in pixels
    uint32_t fillColor = 0; // RGBA
    uint32_t lineColor = 0; // RGBA
    bool isFill = true;
};

struct IggySymbol {
    uint16_t id = 0;
    IggySymbolType type = IggySymbolType::Shape;
    std::string className;
    float width = 0.0f;
    float height = 0.0f;
    std::vector<IggyShapeRecord> shapes;
    std::vector<uint8_t> rawData;
    uint32_t textureId = 0;
};

struct IggyDisplayObject {
    std::string name;
    std::string className;
    uint16_t characterId = 0;
    std::shared_ptr<IggySymbol> symbol;
    int depth = 0;
    float x = 0.0f;
    float y = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float width = 0.0f;
    float height = 0.0f;
    float alpha = 1.0f;
    bool visible = true;
    bool enabled = true;
    int buttonId = -1;
    int controlId = -1;
    int childId = 0;
    bool isSelected = false;
    int currentFrame = 1;
    std::wstring label;
    std::string currentLabel;
    std::unordered_map<std::string, std::shared_ptr<IggyDisplayObject>> children;

    float progressValue = 0.0f;
    std::wstring textureName;
    int selectedSlotIndex = -1;
};

struct Iggy {
    void* userdata = nullptr;
    IggyProperties properties;
    S32 displayWidth = 1280;
    S32 displayHeight = 720;
    std::string swfName;
    std::string documentClass;
    std::vector<std::string> frameLabels;
    std::shared_ptr<IggyDisplayObject> rootObject;
    std::unordered_map<std::string, std::shared_ptr<IggyDisplayObject>> displayObjects;
    std::unordered_map<uint16_t, std::shared_ptr<IggySymbol>> symbols;
    IggyValuePath rootPath;

    int focusedButtonIndex = 0;
    int statsShapes = 0;
    int statsTexts = 0;
    int statsBitmaps = 0;
    int statsButtons = 0;

    // Frame timing & ready-to-tick state
    double lastTickTimeSeconds = 0.0;
    double frameDurationSeconds = 1.0 / 60.0;
    bool needsInitialTick = true;
    bool animationEndCalled = false;

    // HUD state (set by UI methods, read by VR renderer)
    bool hudLoaded = false;
    float hudHealth = 20.0f;
    float hudMaxHealth = 20.0f;
    float hudAbsorption = 0.0f;
    int hudFood = 20;
    float hudSaturation = 5.0f;
    int hudActiveSlot = 0;
    bool hudShowArmour = false;
    bool hudShowAir = false;
    bool hudRidingHorse = false;
    bool hudShowHorseHealth = false;
    float hudHorseHealth = 0.0f;
    std::wstring hudGamertag;
    std::wstring hudSelectedLabel;
    std::wstring hudDragonLabel;
    bool hudDragonVisible = false;
};
