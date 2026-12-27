#include "stdafx.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cwchar>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include "lce_filesystem/FolderFile.h"
#include "AABB.h"
#include "Vec3.h"
#include "Tile.h"
#include "IntCache.h"
#include "compression.h"
#include "EntityRenderDispatcher.h"
#include "TileEntityRenderDispatcher.h"
#include "User.h"
#include "Common/Tutorial/Tutorial.h"
#include "Common/Colours/ColourTable.h"
#include "LevelRenderer.h"
#include "Tesselator.h"
#include "Common/UI/IUIScene_CreativeMenu.h"
#include "Common/UI/UIScene.h"
#include "AddEntityPacket.h"
#include "AnimatePacket.h"
#include "ContainerOpenPacket.h"
#include "SetEntityLinkPacket.h"
#include "../../../../../../neoLegacy/Minecraft.Client/PS3/PS3Extras/ShutdownManager.h"
#include "Common/Audio/SoundEngine.h"
#include "IggyShim.h"

int g_iScreenWidth = 1920;
int g_iScreenHeight = 1080;
int g_rScreenWidth = 1920;
int g_rScreenHeight = 1080;

static std::string WideToUtf8Path(const std::wstring& value)
{
    std::mbstate_t state = {};
    const wchar_t* source = value.c_str();
    const size_t length = 1 + std::wcsrtombs(nullptr, &source, 0, &state);
    if (length == static_cast<size_t>(-1)) return std::string();
    std::string result(length, '\0');
    state = {};
    source = value.c_str();
    std::wcsrtombs(&result[0], &source, length, &state);
    if (!result.empty() && result.back() == '\0') result.pop_back();
    return result;
}

static std::wstring NormalizeRelativePath(std::wstring path)
{
    for (wchar_t& ch : path) if (ch == L'/') ch = L'\\';
    while (!path.empty() && path.front() == L'\\') path.erase(path.begin());
    return path;
}

static void IndexFolder(const std::string& current,
                        const std::wstring& relative,
                        std::unordered_map<std::wstring, std::wstring>& paths)
{
    DIR* dir = opendir(current.c_str());
    if (!dir) return;

    while (dirent* entry = readdir(dir)) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        const std::string full = current + "/" + entry->d_name;
        struct stat info;
        if (stat(full.c_str(), &info) != 0) continue;

        std::wstring name;
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(entry->d_name); *p; ++p)
            name.push_back(static_cast<wchar_t>(*p));
        const std::wstring child = relative.empty() ? name : relative + L"\\" + name;
        if (S_ISDIR(info.st_mode)) {
            IndexFolder(full, child, paths);
        } else {
            paths[child] = std::wstring(full.begin(), full.end());
        }
    }
    closedir(dir);
}

FolderFile::FolderFile(std::wstring folderPath) : m_folderPath(std::move(folderPath))
{
    const std::string root = WideToUtf8Path(m_folderPath);
    IndexFolder(root, L"", m_filePaths);
}

FolderFile::~FolderFile() = default;

std::vector<std::wstring>* FolderFile::getFileList()
{
    auto* result = new std::vector<std::wstring>();
    result->reserve(m_filePaths.size());
    for (const auto& file : m_filePaths) result->push_back(file.first);
    return result;
}

bool FolderFile::hasFile(const std::wstring& filename)
{
    return m_filePaths.find(NormalizeRelativePath(filename)) != m_filePaths.end();
}

int FolderFile::getFileSize(const std::wstring& filename)
{
    const auto it = m_filePaths.find(NormalizeRelativePath(filename));
    if (it == m_filePaths.end()) return -1;
    const std::string path(it->second.begin(), it->second.end());
    struct stat info;
    return stat(path.c_str(), &info) == 0 ? static_cast<int>(info.st_size) : -1;
}

byteArray FolderFile::getFile(const std::wstring& filename)
{
    const auto it = m_filePaths.find(NormalizeRelativePath(filename));
    if (it == m_filePaths.end()) return byteArray();
    const std::string path(it->second.begin(), it->second.end());
    std::ifstream file(path, std::ios::binary);
    if (!file) return byteArray();
    std::vector<BYTE> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    BYTE* data = bytes.empty() ? nullptr : new BYTE[bytes.size()];
    if (data) memcpy(data, bytes.data(), bytes.size());
    return byteArray(data, static_cast<unsigned int>(bytes.size()));
}

bool FileExists(const char* path)
{
    struct stat info;
    return path && stat(path, &info) == 0;
}

bool UISceneHasInputFocus(Iggy* movie)
{
    if (!movie || !movie->userdata) return false;
    auto* scene = static_cast<UIScene*>(movie->userdata);
    return scene->getMovie() == movie && scene->isVisible() &&
           scene->canHandleInput() && scene->hasFocus(0);
}

void MainThreadTLSInit()
{
    Tesselator::CreateNewThreadStorage(1024 * 1024);
    Vec3::CreateNewThreadStorage();
    AABB::CreateNewThreadStorage();
    Tile::CreateNewThreadStorage();
    Compression::CreateNewThreadStorage();
    IntCache::CreateNewThreadStorage();
}

extern "C" void MinecraftClient_RunStaticCtors()
{
    EntityRenderDispatcher::staticCtor();
    TileEntityRenderDispatcher::staticCtor();
    User::staticCtor();
    Tutorial::staticCtor();
    ColourTable::staticCtor();
    app.loadDefaultGameRules();
#ifdef _LARGE_WORLDS
    LevelRenderer::staticCtor();
#endif
    IUIScene_CreativeMenu::staticCtor();
}

void ShutdownManager::Initialise() {}
void ShutdownManager::StartShutdown() {}
void ShutdownManager::MainThreadHandleShutdown() {}
void ShutdownManager::HasStarted(ShutdownManager::EThreadId) {}
void ShutdownManager::HasStarted(ShutdownManager::EThreadId, C4JThread::EventArray*) {}
bool ShutdownManager::ShouldRun(ShutdownManager::EThreadId) { return true; }
void ShutdownManager::HasFinished(ShutdownManager::EThreadId) {}

const int IUIScene_CreativeMenu::TabSpec::MAX_SIZE;

const int AnimatePacket::SWING;
const int AnimatePacket::HURT;
const int AnimatePacket::CRITICAL_HIT;
const int AnimatePacket::MAGIC_CRITICAL_HIT;
const int AnimatePacket::WAKE_UP;
const int AnimatePacket::EAT;

const int SetEntityLinkPacket::RIDING;
const int SetEntityLinkPacket::LEASH;

const int ContainerOpenPacket::WORKBENCH;
const int ContainerOpenPacket::REPAIR_TABLE;
const int ContainerOpenPacket::FIREWORKS;

const int AddEntityPacket::BOAT;
const int AddEntityPacket::ITEM;
const int AddEntityPacket::MINECART;
const int AddEntityPacket::FISH_HOOK;
const int AddEntityPacket::ARROW;
const int AddEntityPacket::SNOWBALL;
const int AddEntityPacket::THROWN_POTION;
const int AddEntityPacket::THROWN_EXPBOTTLE;
const int AddEntityPacket::THROWN_ENDERPEARL;
const int AddEntityPacket::EYEOFENDERSIGNAL;
const int AddEntityPacket::FIREWORKS;
const int AddEntityPacket::EGG;
const int AddEntityPacket::PRIMED_TNT;
const int AddEntityPacket::ENDER_CRYSTAL;
const int AddEntityPacket::FALLING;
const int AddEntityPacket::ITEM_FRAME;
const int AddEntityPacket::LEASH_KNOT;

