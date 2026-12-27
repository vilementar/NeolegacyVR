#include "stdafx.h"
#include "Textures.h"
#include "AbstractTexturePack.h"
#include "../Minecraft.World/InputOutputStream.h"
#include "../Minecraft.World/StringHelpers.h"
#include "Common/UI/UI.h"

#ifdef __ANDROID__
#include <android/asset_manager.h>
extern AAssetManager* g_AssetManager;
#endif

AbstractTexturePack::AbstractTexturePack(DWORD id, File *file, const wstring &name, TexturePack *fallback) : id(id), name(name)
{
	// 4J init
	textureId = -1;
	m_colourTable = nullptr;


	this->file = file;
	this->fallback = fallback;

	m_iconData = nullptr;
	m_iconSize = 0;

	m_comparisonData = nullptr;
	m_comparisonSize = 0;

	// 4J Stu - These calls need to be in the most derived version of the class
	//loadIcon();
	//loadDescription();
}

wstring AbstractTexturePack::trim(wstring line)
{
	if (!line.empty() && line.length() > 34)
	{
		line = line.substr(0, 34);
	}
	return line;
}

void AbstractTexturePack::loadIcon()
{
#ifdef _XBOX
	// 4J Stu - Temporary only	
	const DWORD LOCATOR_SIZE = 256; // Use this to allocate space to hold a ResourceLocator string 
	WCHAR szResourceLocator[ LOCATOR_SIZE ];

	const ULONG_PTR c_ModuleHandle = (ULONG_PTR)GetModuleHandle(nullptr);
	swprintf(szResourceLocator, LOCATOR_SIZE ,L"section://%X,%ls#%ls",c_ModuleHandle,L"media", L"media/Graphics/TexturePackIcon.png");

	UINT size = 0;
	HRESULT hr = XuiResourceLoadAllNoLoc(szResourceLocator, &m_iconData, &size);
	m_iconSize = size;
#endif
}

void AbstractTexturePack::loadComparison()
{
#ifdef _XBOX
	// 4J Stu - Temporary only	
	const DWORD LOCATOR_SIZE = 256; // Use this to allocate space to hold a ResourceLocator string 
	WCHAR szResourceLocator[ LOCATOR_SIZE ];

	const ULONG_PTR c_ModuleHandle = (ULONG_PTR)GetModuleHandle(nullptr);
	swprintf(szResourceLocator, LOCATOR_SIZE ,L"section://%X,%ls#%ls",c_ModuleHandle,L"media", L"media/Graphics/DefaultPack_Comparison.png");

	UINT size = 0;
	HRESULT hr = XuiResourceLoadAllNoLoc(szResourceLocator, &m_comparisonData, &size);
	m_comparisonSize = size;
#endif
}

void AbstractTexturePack::loadDescription()
{
	// 4J Unused currently
#if 0
	InputStream *inputStream = nullptr;
	BufferedReader *br = nullptr;
	//try {
	inputStream = getResourceImplementation(L"/pack.txt");
	br = new BufferedReader(new InputStreamReader(inputStream));
	desc1 = trim(br->readLine());
	desc2 = trim(br->readLine());
	//} catch (IOException ignored) {
	//} finally {
	// TODO [EB]: use IOUtils.closeSilently()
	//	try {
	if (br != nullptr)
	{
		br->close();
		delete br;
	}
	if (inputStream != nullptr)
	{
		inputStream->close();
		delete inputStream;
	}
	//	} catch (IOException ignored) {
	//	}
	//}
#endif
}

void AbstractTexturePack::loadName()
{
}

InputStream *AbstractTexturePack::getResource(const wstring &name, bool allowFallback) //throws IOException
{
	app.DebugPrintf("texture - %ls\n",name.c_str());
	InputStream *is = getResourceImplementation(name);
	if (is == nullptr && fallback != nullptr && allowFallback)
	{
		is = fallback->getResource(name, true);
	}

	return is;
}

// 4J Currently removed due to override in TexturePack class
//InputStream *AbstractTexturePack::getResource(const wstring &name) //throws IOException
//{
//	return getResource(name, true);
//}

void AbstractTexturePack::unload(Textures *textures)
{
	if (iconImage != nullptr && textureId != -1)
	{
		textures->releaseTexture(textureId);
	}
}

void AbstractTexturePack::load(Textures *textures)
{
	if (iconImage != nullptr)
	{
		if (textureId == -1)
		{
			textureId = textures->getTexture(iconImage);
		}
		glBindTexture(GL_TEXTURE_2D, textureId);
		textures->clearLastBoundId();
	}
	else
	{
		// 4J Stu - Don't do this
		//textures->bindTexture(L"/gui/unknown_pack.png");
	}
}

bool AbstractTexturePack::hasFile(const wstring &name, bool allowFallback)
{
	bool hasFile = this->hasFile(name);

	return !hasFile && (allowFallback && fallback != nullptr) ? fallback->hasFile(name, allowFallback) : hasFile;
}

DWORD AbstractTexturePack::getId()
{
	return id;
}

wstring AbstractTexturePack::getName()
{
	return texname;
}

wstring AbstractTexturePack::getWorldName()
{
	return m_wsWorldName;
}

wstring AbstractTexturePack::getDesc1()
{
	return desc1;
}

wstring AbstractTexturePack::getDesc2()
{
	return desc2;
}

wstring AbstractTexturePack::getAnimationString(const wstring &textureName, const wstring &path, bool allowFallback)
{
	return getAnimationString(textureName, path);
}

#ifdef __ANDROID__
#include <android/asset_manager.h>
extern AAssetManager* g_AssetManager;
#endif

wstring AbstractTexturePack::getAnimationString(const wstring &textureName, const wstring &path)
{
#ifdef __ANDROID__
	if (g_AssetManager)
	{
		// Convert path + textureName + ".txt" to forward-slash UTF-8 asset path.
		auto toUtf8Slashes = [](const wstring& ws) {
			std::string s;
			s.reserve(ws.size());
			for (wchar_t ch : ws) {
				char c = (ch == L'\\') ? '/' : (char)(ch & 0x7F);
				if (c == '/' && !s.empty() && s.back() == '/') continue;
				s.push_back(c);
			}
			while (!s.empty() && s.front() == '/') s.erase(s.begin());
			return s;
		};
		std::string rel = toUtf8Slashes(path + textureName + L".txt");
		std::string candidates[3] = {
			"res/TitleUpdate/res/" + rel,
			"Common/res/TitleUpdate/res/" + rel,
			"res/" + rel
		};
		std::string data;
		bool found = false;
		for (int i = 0; i < 3; ++i)
		{
			AAsset* asset = AAssetManager_open(g_AssetManager, candidates[i].c_str(), AASSET_MODE_BUFFER);
			if (asset)
			{
				off_t len = AAsset_getLength(asset);
				if (len > 0)
				{
					data.resize((size_t)len);
					AAsset_read(asset, &data[0], (size_t)len);
				}
				AAsset_close(asset);
				found = true;
				break;
			}
		}
		if (found)
		{
			wstring result;
			std::string line;
			for (size_t i = 0; i <= data.size(); ++i)
			{
				char c = (i < data.size()) ? data[i] : '\n';
				if (c == '\r' || c == '\n')
				{
					size_t a = line.find_first_not_of(" \t");
					if (a != std::string::npos)
					{
						size_t b = line.find_last_not_of(" \t");
						if (!result.empty()) result.append(L",");
						for (size_t j = a; j <= b; ++j) result.push_back((wchar_t)(unsigned char)line[j]);
					}
					line.clear();
				}
				else
				{
					line.push_back(c);
				}
			}
			if (result.empty())
			{
				// Empty .txt (e.g. fire_1.txt, water_flow.txt, lava_flow.txt) means sequential frames.
				return L"0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31";
			}
			return result;
		}
	}
#endif
	wstring animationDefinitionFile = textureName + L".txt";

	bool requiresFallback = !hasFile(L"\\" + textureName + L".png", false);
	
	wstring result = L"";

	InputStream *fileStream = getResource(L"\\" + path + animationDefinitionFile, requiresFallback);

	if(fileStream)
	{
		//Minecraft::getInstance()->getLogger().info("Found animation info for: " + animationDefinitionFile);
#ifndef _CONTENT_PACKAGE
		app.DebugPrintf("Found animation info for: %ls\n", animationDefinitionFile.c_str() );
#endif
		InputStreamReader isr(fileStream);
		BufferedReader br(&isr);


		wstring line = br.readLine();
		while (!line.empty())
		{
			line = trimString(line);
			if (line.length() > 0)
			{
				result.append(L",");
				result.append(line);
			}
			line = br.readLine();
		}
		delete fileStream;
	}

	return result;
}

BufferedImage *AbstractTexturePack::getImageResource(const wstring& File, bool filenameHasExtension /*= false*/, bool bTitleUpdateTexture /*=false*/, const wstring &drive /*=L""*/)
{
	const char *pchTexture=wstringtofilename(File);
	app.DebugPrintf("AbstractTexturePack::getImageResource - %s, drive is %s\n",pchTexture, wstringtofilename(drive));

	return new BufferedImage(TexturePack::getResource(L"/" + File),filenameHasExtension,bTitleUpdateTexture,drive);
}

void AbstractTexturePack::loadDefaultUI()
{
#ifdef _XBOX
	// load from the .xzp file
	const ULONG_PTR c_ModuleHandle = (ULONG_PTR)GetModuleHandle(nullptr);

	// Load new skin
	const DWORD LOCATOR_SIZE = 256; // Use this to allocate space to hold a ResourceLocator string 
	WCHAR szResourceLocator[ LOCATOR_SIZE ];

	swprintf(szResourceLocator, LOCATOR_SIZE,L"section://%X,%ls#%ls",c_ModuleHandle,L"media", L"media/skin_Minecraft.xur");
	
	XuiFreeVisuals(L"");
	app.LoadSkin(szResourceLocator,nullptr);//L"TexturePack");
	//CXuiSceneBase::GetInstance()->SetVisualPrefix(L"TexturePack");
	CXuiSceneBase::GetInstance()->SkinChanged(CXuiSceneBase::GetInstance()->m_hObj);
#else
	ui.ReloadSkin();
#endif
}

void AbstractTexturePack::loadColourTable()
{
	loadDefaultColourTable();
	loadDefaultHTMLColourTable();
}

void AbstractTexturePack::loadDefaultColourTable()
{
	// Load the file
#ifdef __PS3__
	// need to check if it's a BD build, so pass in the name
	File coloursFile(AbstractTexturePack::getPath(true,app.GetBootedFromDiscPatch()?"colours.col":nullptr).append(L"res/colours.col"));

#else
	File coloursFile(AbstractTexturePack::getPath(true).append(L"res/colours.col"));
#endif


	if(coloursFile.exists())
	{
		DWORD dwLength = coloursFile.length();
		byteArray data(static_cast<unsigned int>(dwLength));

		FileInputStream fis(coloursFile);
		fis.read(data,0,dwLength);
		fis.close();
		if(m_colourTable != nullptr) delete m_colourTable;
		m_colourTable = new ColourTable(data.data, dwLength);

		delete [] data.data;
	}
#ifdef __ANDROID__
	else if (g_AssetManager)
	{
		const char* candidates[] = {
			"res/TitleUpdate/res/colours.col",
			"Common/res/TitleUpdate/res/colours.col",
			"colours.col",
			"res/colours.col"
		};
		AAsset* asset = nullptr;
		const char* chosenPath = nullptr;
		for (const char* path : candidates)
		{
			asset = AAssetManager_open(g_AssetManager, path, AASSET_MODE_STREAMING);
			if (asset)
			{
				chosenPath = path;
				break;
			}
		}
		if (asset)
		{
			off_t length = AAsset_getLength(asset);
			if (length > 0)
			{
				std::vector<uint8_t> buffer(length);
				int readBytes = AAsset_read(asset, buffer.data(), length);
				if (readBytes > 0)
				{
					if (m_colourTable != nullptr) delete m_colourTable;
					m_colourTable = new ColourTable((PBYTE)buffer.data(), (DWORD)readBytes);
					app.DebugPrintf("Loaded colours table from asset: %s (%d bytes)\n", chosenPath, readBytes);
				}
			}
			AAsset_close(asset);
		}
		else
		{
			app.DebugPrintf("Failed to load colours table from assets\n");
			if (m_colourTable == nullptr) m_colourTable = new ColourTable(nullptr, 0);
		}
	}
#endif
	else
	{
		app.DebugPrintf("Failed to load the default colours table\n");
		// app.FatalLoadError();
	}

	if (m_colourTable == nullptr)
	{
		m_colourTable = new ColourTable(nullptr, 0);
	}
}

void AbstractTexturePack::loadDefaultHTMLColourTable()
{
#ifdef _XBOX
	// load from the .xzp file
	const ULONG_PTR c_ModuleHandle = (ULONG_PTR)GetModuleHandle(nullptr);

	const DWORD LOCATOR_SIZE = 256; // Use this to allocate space to hold a ResourceLocator string 
	WCHAR szResourceLocator[ LOCATOR_SIZE ];

	// Try and load the HTMLColours.col based off the common XML first, before the deprecated xuiscene_colourtable	
	wsprintfW(szResourceLocator,L"section://%X,%s#%s",c_ModuleHandle,L"media", L"media/HTMLColours.col");
	BYTE *data;
	UINT dataLength;
	if(XuiResourceLoadAll(szResourceLocator, &data, &dataLength) == S_OK)
	{
		m_colourTable->loadColoursFromData(data,dataLength);

		XuiFree(data);
	}
	else
	{
		wsprintfW(szResourceLocator,L"section://%X,%s#%s",c_ModuleHandle,L"media", L"media/");
		HXUIOBJ hScene;
		HRESULT hr = XuiSceneCreate(szResourceLocator,L"xuiscene_colourtable.xur", nullptr, &hScene);

		if(HRESULT_SUCCEEDED(hr))
		{
			loadHTMLColourTableFromXuiScene(hScene);
		}
	}
#else
	if(app.hasArchiveFile(L"HTMLColours.col"))
	{
		byteArray textColours = app.getArchiveFile(L"HTMLColours.col");
		if (m_colourTable)
			m_colourTable->loadColoursFromData(textColours.data,textColours.length);

		delete [] textColours.data;
	}
#ifdef __ANDROID__
	else if (g_AssetManager && m_colourTable)
	{
		const char* candidates[] = {
			"HTMLColours.col",
			"Media/HTMLColours.col",
			"Common/Media/HTMLColours.col",
			"res/HTMLColours.col"
		};
		AAsset* asset = nullptr;
		const char* chosenPath = nullptr;
		for (const char* path : candidates)
		{
			asset = AAssetManager_open(g_AssetManager, path, AASSET_MODE_STREAMING);
			if (asset)
			{
				chosenPath = path;
				break;
			}
		}
		if (asset)
		{
			off_t length = AAsset_getLength(asset);
			if (length > 0)
			{
				std::vector<uint8_t> buffer(length);
				int readBytes = AAsset_read(asset, buffer.data(), length);
				if (readBytes > 0)
				{
					m_colourTable->loadColoursFromData((PBYTE)buffer.data(), (DWORD)readBytes);
					app.DebugPrintf("Loaded HTML colours table from asset: %s (%d bytes)\n", chosenPath, readBytes);
				}
			}
			AAsset_close(asset);
		}
	}
#endif
#endif
}

#ifdef _XBOX
void AbstractTexturePack::loadHTMLColourTableFromXuiScene(HXUIOBJ hObj)
{
	HXUIOBJ child;
	HRESULT hr = XuiElementGetFirstChild(hObj, &child);

	while(HRESULT_SUCCEEDED(hr) && child != nullptr)
	{
		LPCWSTR childName;
		XuiElementGetId(child,&childName);
		m_colourTable->setColour(childName,XuiTextElementGetText(child));

		//eMinecraftTextColours colourIndex = eTextColor_NONE;
		//for(int i = 0; i < (int)eTextColor_MAX; i++)
		//{
		//	if(wcscmp(HTMLColourTableElements[i],childName)==0)
		//	{
		//		colourIndex = (eMinecraftTextColours)i;
		//		break;
		//	}
		//}

		//LPCWSTR stringValue = XuiTextElementGetText(child);

		//m_htmlColourTable[colourIndex] = XuiTextElementGetText(child);

		hr = XuiElementGetNext(child, &child);
	}
}
#endif

void AbstractTexturePack::loadUI()
{
	loadColourTable();
	
#ifdef _XBOX
	CXuiSceneBase::GetInstance()->SkinChanged(CXuiSceneBase::GetInstance()->m_hObj);
#endif
}

void AbstractTexturePack::unloadUI()
{
	// Do nothing
}

wstring AbstractTexturePack::getXuiRootPath()
{
	const ULONG_PTR c_ModuleHandle = (ULONG_PTR)GetModuleHandle(nullptr);

	// Load new skin
	const DWORD LOCATOR_SIZE = 256; // Use this to allocate space to hold a ResourceLocator string 
	WCHAR szResourceLocator[ LOCATOR_SIZE ];

	swprintf(szResourceLocator, LOCATOR_SIZE,L"section://%X,%ls#%ls",c_ModuleHandle,L"media", L"media/");
	return szResourceLocator;
}

PBYTE AbstractTexturePack::getPackIcon(DWORD &dwImageBytes)
{
	if(m_iconSize == 0 || m_iconData == nullptr) loadIcon();
	dwImageBytes = m_iconSize;
	return m_iconData;
}

PBYTE AbstractTexturePack::getPackComparison(DWORD &dwImageBytes)
{
	if(m_comparisonSize == 0 || m_comparisonData == nullptr) loadComparison();

	dwImageBytes = m_comparisonSize;
	return m_comparisonData;
}

unsigned int AbstractTexturePack::getDLCParentPackId()
{
	return 0;
}

unsigned char AbstractTexturePack::getDLCSubPackId()
{
	return 0;
}