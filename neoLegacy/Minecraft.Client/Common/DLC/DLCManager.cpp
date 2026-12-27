#include "stdafx.h"
#include <algorithm>
#include "DLCManager.h"
#include "DLCPack.h"
#include "DLCFile.h"
#include "../../../Minecraft.World/StringHelpers.h"
#include "../../Minecraft.h"
#include "../../TexturePackRepository.h"
#include "Common/UI/UI.h"

const WCHAR *DLCManager::wchTypeNamesA[]=
{
	L"XMLVERSION",
	L"DISPLAYNAME",
	L"THEMENAME",
	L"FREE", 
	L"CREDIT",
	L"CAPEPATH",
	L"BOX",
	L"ANIM",
	L"PACKID",
	L"NETHERPARTICLECOLOUR",
	L"ENCHANTTEXTCOLOUR",
	L"ENCHANTTEXTFOCUSCOLOUR",
	L"DATAPATH",
	L"PACKVERSION",
};

DLCManager::DLCManager()
{
	//m_bNeedsUpdated = true;
	m_bNeedsCorruptCheck = true;
}

DLCManager::~DLCManager()
{
	for ( DLCPack *pack : m_packs )
	{
		if ( pack )
			delete pack;
	}
}

DLCManager::EDLCParameterType DLCManager::getParameterType(const wstring &paramName)
{
	EDLCParameterType type = e_DLCParamType_Invalid;

	for(DWORD i = 0; i < e_DLCParamType_Max; ++i)
	{
		if(paramName.compare(wchTypeNamesA[i]) == 0)
		{
			type = static_cast<EDLCParameterType>(i);
			break;
		}
	}

	return type;
}

DWORD DLCManager::getPackCount(EDLCType type /*= e_DLCType_All*/)
{
	DWORD packCount = 0;
	if( type != e_DLCType_All )
	{
		for( DLCPack *pack : m_packs )
		{
			if( pack && pack->getDLCItemsCount(type) > 0 )
			{
				++packCount;
			}
		}
	}
	else
	{
		packCount = static_cast<DWORD>(m_packs.size());
	}
	return packCount;
}

void DLCManager::addPack(DLCPack *pack)
{
	m_packs.push_back(pack);
}

void DLCManager::removePack(DLCPack *pack)
{
	if(pack != nullptr)
	{
		auto it = find(m_packs.begin(), m_packs.end(), pack);
		if(it != m_packs.end() ) m_packs.erase(it);
		delete pack;
	}
}

void DLCManager::removeAllPacks(void)
{
	for( DLCPack *pack : m_packs )
	{
		if ( pack )
			delete pack;
	}

	m_packs.clear();
}

void DLCManager::LanguageChanged(void)
{
	for( DLCPack *pack : m_packs )
	{
		// update the language
		pack->UpdateLanguage();
	}
}

DLCPack *DLCManager::getPack(const wstring &name)
{
	DLCPack *pack = nullptr;
	//DWORD currentIndex = 0;
	for( DLCPack * currentPack : m_packs )
	{
		wstring wsName=currentPack->getName();

		if(wsName.compare(name) == 0)
		{
			pack = currentPack;
			break;
		}
	}
	return pack;
}

#ifdef _XBOX_ONE
DLCPack *DLCManager::getPackFromProductID(const wstring &productID)
{
	DLCPack *pack = nullptr;
	for( DLCPack *currentPack : m_packs )
	{
		wstring wsName=currentPack->getPurchaseOfferId();

		if(wsName.compare(productID) == 0)
		{
			pack = currentPack;
			break;
		}
	}
	return pack;
}
#endif

DLCPack *DLCManager::getPack(DWORD index, EDLCType type /*= e_DLCType_All*/)
{
	DLCPack *pack = nullptr;
	if( type != e_DLCType_All )
	{
		DWORD currentIndex = 0;
		for( DLCPack *currentPack : m_packs )
		{
			if(currentPack->getDLCItemsCount(type)>0)
			{
				if(currentIndex == index)
				{
					pack = currentPack;
					break;
				}
				++currentIndex;
			}
		}
	}
	else
	{
		if(index >= m_packs.size())
		{
			app.DebugPrintf("DLCManager: Trying to access a DLC pack beyond the range of valid packs\n");
			DEBUG_BREAK();
		}
		pack = m_packs[index];
	}

	return pack;
}

DWORD DLCManager::getPackIndex(DLCPack *pack, bool &found, EDLCType type /*= e_DLCType_All*/)
{
	DWORD foundIndex = 0;
	found = false;
	if(pack == nullptr)
	{
		app.DebugPrintf("DLCManager: Attempting to find the index for a nullptr pack\n");
		return foundIndex;
	}
	if( type != e_DLCType_All )
	{
		DWORD index = 0;
		for( DLCPack *thisPack : m_packs )
		{
			if(thisPack->getDLCItemsCount(type)>0)
			{
				if(thisPack == pack)
				{
					found = true;
					foundIndex = index;
					break;
				}
				++index;
			}
		}
	}
	else
	{
		DWORD index = 0;
		for( DLCPack *thisPack : m_packs )
		{
			if(thisPack == pack)
			{
				found = true;
				foundIndex = index;
				break;
			}
			++index;
		}
	}
	return foundIndex;
}

DWORD DLCManager::getPackIndexContainingSkin(const wstring &path, bool &found)
{
	DWORD foundIndex = 0;
	found = false;
	DWORD index = 0;
	for( DLCPack *pack : m_packs )
	{
		if(pack->getDLCItemsCount(e_DLCType_Skin)>0)
		{
			if(pack->doesPackContainSkin(path))
			{
				foundIndex = index;
				found = true;
				break;
			}
			++index;
		}
	}
	return foundIndex;
}

DLCPack *DLCManager::getPackContainingSkin(const wstring &path)
{
	DLCPack *foundPack = nullptr;
	for( DLCPack *pack : m_packs )
	{
		if(pack->getDLCItemsCount(e_DLCType_Skin)>0)
		{
			if(pack->doesPackContainSkin(path))
			{
				foundPack = pack;
				break;
			}
		}
	}
	return foundPack;
}

DLCSkinFile *DLCManager::getSkinFile(const wstring &path)
{
	DLCSkinFile *foundSkinfile = nullptr;
	for( DLCPack *pack : m_packs )
	{
		foundSkinfile=pack->getSkinFile(path);
		if(foundSkinfile!=nullptr)
		{
			break;
		}
	}
	return foundSkinfile;
}

DWORD DLCManager::checkForCorruptDLCAndAlert(bool showMessage /*= true*/)
{
	DWORD corruptDLCCount = m_dwUnnamedCorruptDLCCount;	
	DLCPack *firstCorruptPack = nullptr;

	for( DLCPack *pack : m_packs )
	{
		if( pack->IsCorrupt() )
		{
			++corruptDLCCount;
			if(firstCorruptPack == nullptr) firstCorruptPack = pack;
		}
	}

	if(corruptDLCCount > 0 && showMessage)
	{
		UINT uiIDA[1];
		uiIDA[0]=IDS_CONFIRM_OK;
		if(corruptDLCCount == 1 && firstCorruptPack != nullptr)
		{
			// pass in the pack format string
			WCHAR wchFormat[132];
			swprintf(wchFormat, 132, L"%ls\n\n%%ls", firstCorruptPack->getName().c_str());

			C4JStorage::EMessageResult result = ui.RequestErrorMessage( IDS_CORRUPT_DLC_TITLE, IDS_CORRUPT_DLC, uiIDA,1,ProfileManager.GetPrimaryPad(),nullptr,nullptr,wchFormat);

		}
		else
		{
			C4JStorage::EMessageResult result = ui.RequestErrorMessage( IDS_CORRUPT_DLC_TITLE, IDS_CORRUPT_DLC_MULTIPLE, uiIDA,1,ProfileManager.GetPrimaryPad());
		}
	}

	SetNeedsCorruptCheck(false);

	return corruptDLCCount;
}

bool DLCManager::readDLCDataFile(DWORD &dwFilesProcessed, const wstring &path, DLCPack *pack, bool fromArchive)
{
	return readDLCDataFile( dwFilesProcessed, wstringtofilename(path), pack, fromArchive);
}


bool DLCManager::readDLCDataFile(DWORD &dwFilesProcessed, const string &path, DLCPack *pack, bool fromArchive)
{
	wstring wPath = convStringToWstring(path);
	if (fromArchive && app.getArchiveFileSize(wPath) >= 0)
	{
		byteArray bytes = app.getArchiveFile(wPath);
		return processDLCDataFile(dwFilesProcessed, bytes.data, bytes.length, pack);
	}
	else if (fromArchive) return false;

#ifdef _WINDOWS64
	string finalPath = StorageManager.GetMountedPath(path.c_str());
	if(finalPath.size() == 0) finalPath = path;
	HANDLE file = CreateFile(finalPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#elif defined(_DURANGO)
	wstring finalPath = StorageManager.GetMountedPath(wPath.c_str());
	if(finalPath.size() == 0) finalPath = wPath;
	HANDLE file = CreateFile(finalPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
	HANDLE file = CreateFile(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#endif
	if( file == INVALID_HANDLE_VALUE )
	{
		DWORD error = GetLastError();
		app.DebugPrintf("Failed to open DLC data file with error code %d (%x)\n", error, error);
		if( dwFilesProcessed == 0 ) removePack(pack);
		assert(false);
		return false;
	}

	DWORD bytesRead,dwFileSize = GetFileSize(file,nullptr);
	PBYTE pbData =  (PBYTE) new BYTE[dwFileSize];
	BOOL bSuccess = ReadFile(file,pbData,dwFileSize,&bytesRead,nullptr);
	if(bSuccess==FALSE)
	{
		// need to treat the file as corrupt, and flag it, so can't call fatal error
		//app.FatalLoadError();
	}
	else
	{
		CloseHandle(file);
	}
	if(bSuccess==FALSE)
	{
		// Corrupt or some other error. In any case treat as corrupt
		app.DebugPrintf("Failed to read %s from DLC content package\n", path.c_str());
		pack->SetIsCorrupt( true );
		SetNeedsCorruptCheck(true);
		return false;
	}
	return processDLCDataFile(dwFilesProcessed, pbData, bytesRead, pack);
}

bool DLCManager::processDLCDataFile(DWORD &dwFilesProcessed, PBYTE pbData, DWORD dwLength, DLCPack *pack)
{
#ifdef __ANDROID__
	if (!pbData || !pack || dwLength < sizeof(unsigned int) * 2)
		return false;

	struct AndroidDlcParameter
	{
		unsigned int type;
		wstring value;
	};
	struct AndroidDlcFile
	{
		unsigned int size;
		unsigned int type;
		wstring path;
		vector<AndroidDlcParameter> parameters;
		size_t dataOffset;
	};

	pack->SetDataPointer(pbData);
	size_t offset = 0;
	auto readUInt32 = [&](unsigned int &value, bool swapEndian) -> bool
	{
		if (offset > dwLength || dwLength - offset < sizeof(value))
			return false;
		memcpy(&value, pbData + offset, sizeof(value));
		offset += sizeof(value);
		if (swapEndian)
			value = SwapInt32(value);
		return true;
	};
	auto readUtf16String = [&](unsigned int charCount, bool swapEndian, wstring &value) -> bool
	{
		if (offset > dwLength || dwLength - offset < sizeof(uint16_t) * 2)
			return false;
		const size_t remainingUnits = (dwLength - offset) / sizeof(uint16_t);
		if (charCount >= remainingUnits)
			return false;

		vector<uint32_t> codepoints;
		codepoints.reserve(charCount);
		for (unsigned int i = 0; i < charCount; ++i)
		{
			uint16_t unit;
			memcpy(&unit, pbData + offset, sizeof(unit));
			offset += sizeof(unit);
			if (swapEndian)
				unit = SwapInt16(unit);

			if (unit >= 0xd800 && unit <= 0xdbff && i + 1 < charCount)
			{
				uint16_t low;
				memcpy(&low, pbData + offset, sizeof(low));
				if (swapEndian)
					low = SwapInt16(low);
				if (low >= 0xdc00 && low <= 0xdfff)
				{
					offset += sizeof(low);
					++i;
					codepoints.push_back(0x10000 + ((unit - 0xd800) << 10) + (low - 0xdc00));
					continue;
				}
			}
			codepoints.push_back(unit);
		}

		uint16_t terminator;
		memcpy(&terminator, pbData + offset, sizeof(terminator));
		offset += sizeof(terminator);
		if (swapEndian)
			terminator = SwapInt16(terminator);
		if (terminator != 0)
			return false;
		if (offset > dwLength || dwLength - offset < sizeof(uint16_t))
			return false;
		offset += sizeof(uint16_t);

		value.clear();
		for (uint32_t cp : codepoints)
		{
			if (sizeof(wchar_t) == 2 && cp > 0xffff)
			{
				cp -= 0x10000;
				value.push_back(static_cast<wchar_t>(0xd800 + (cp >> 10)));
				value.push_back(static_cast<wchar_t>(0xdc00 + (cp & 0x3ff)));
			}
			else
			{
				value.push_back(static_cast<wchar_t>(cp));
			}
		}
		return true;
	};
	auto readParameters = [&](unsigned int count, bool swapEndian, vector<AndroidDlcParameter> &parameters) -> bool
	{
		if (offset > dwLength || count > (dwLength - offset) / (sizeof(unsigned int) * 2 + sizeof(uint16_t)))
			return false;
		parameters.clear();
		parameters.reserve(count);
		for (unsigned int i = 0; i < count; ++i)
		{
			AndroidDlcParameter parameter;
			unsigned int charCount;
			if (!readUInt32(parameter.type, swapEndian) || !readUInt32(charCount, swapEndian) ||
				!readUtf16String(charCount, swapEndian, parameter.value))
				return false;
			parameters.push_back(std::move(parameter));
		}
		return true;
	};

	unsigned int version;
	if (!readUInt32(version, false))
		return false;
	bool swapEndian = false;
	if (version > CURRENT_DLC_VERSION_NUM)
	{
		version = SwapInt32(version);
		if (version > CURRENT_DLC_VERSION_NUM)
		{
			app.DebugPrintf("Unknown Android DLC version\n");
			return false;
		}
		swapEndian = true;
	}

	unsigned int parameterCount;
	vector<AndroidDlcParameter> parameterTypes;
	if (!readUInt32(parameterCount, swapEndian) || !readParameters(parameterCount, swapEndian, parameterTypes))
		return false;

	unordered_map<int, EDLCParameterType> parameterMapping;
	bool xmlVersion = false;
	for (const AndroidDlcParameter &parameter : parameterTypes)
	{
		const EDLCParameterType type = getParameterType(parameter.value);
		if (type != e_DLCParamType_Invalid)
		{
			parameterMapping[parameter.type] = type;
			xmlVersion = xmlVersion || type == e_DLCParamType_XMLVersion;
		}
	}
	if (xmlVersion)
	{
		unsigned int ignoredXmlVersion;
		if (!readUInt32(ignoredXmlVersion, swapEndian))
			return false;
	}

	unsigned int fileCount;
	if (!readUInt32(fileCount, swapEndian) ||
		fileCount > (dwLength - offset) / (sizeof(unsigned int) * 3 + sizeof(uint16_t)))
		return false;

	vector<AndroidDlcFile> files;
	files.reserve(fileCount);
	for (unsigned int i = 0; i < fileCount; ++i)
	{
		AndroidDlcFile file{};
		unsigned int charCount;
		if (!readUInt32(file.size, swapEndian) || !readUInt32(file.type, swapEndian) ||
			!readUInt32(charCount, swapEndian) || !readUtf16String(charCount, swapEndian, file.path) ||
			file.type >= e_DLCType_Max)
			return false;
		files.push_back(std::move(file));
	}

	for (AndroidDlcFile &file : files)
	{
		if (!readUInt32(parameterCount, swapEndian) ||
			!readParameters(parameterCount, swapEndian, file.parameters) ||
			offset > dwLength || file.size > dwLength - offset)
			return false;
		file.dataOffset = offset;
		offset += file.size;
	}

	for (const AndroidDlcFile &file : files)
	{
		const EDLCType type = static_cast<EDLCType>(file.type);
		DLCPack *texturePack = nullptr;
		DLCFile *dlcFile = nullptr;
		if (type == e_DLCType_TexturePack)
		{
			texturePack = new DLCPack(pack->getName(), pack->getLicenseMask());
			texturePack->setParentPack(pack);
		}
		else if (type != e_DLCType_PackConfig)
		{
			dlcFile = pack->addFile(type, file.path);
		}

		for (const AndroidDlcParameter &parameter : file.parameters)
		{
			auto mapping = parameterMapping.find(parameter.type);
			if (mapping == parameterMapping.end())
				continue;
			if (type == e_DLCType_PackConfig)
				pack->addParameter(mapping->second, parameter.value);
			else if (dlcFile)
				dlcFile->addParameter(mapping->second, parameter.value);
			else if (texturePack)
				texturePack->addParameter(mapping->second, parameter.value);
		}

		PBYTE fileData = pbData + file.dataOffset;
		if (texturePack)
		{
			DWORD childFilesProcessed = 0;
			const bool validPack = processDLCDataFile(childFilesProcessed, fileData, file.size, texturePack);
			if (!validPack || childFilesProcessed == 0)
			{
				delete texturePack;
				continue;
			}
			pack->addChildPack(texturePack);
			if (texturePack->getDLCItemsCount(e_DLCType_Texture) > 0)
				Minecraft::GetInstance()->skins->addTexturePackFromDLC(texturePack, texturePack->GetPackId());
			++dwFilesProcessed;
		}
		else if (dlcFile)
		{
			dlcFile->addData(fileData, file.size);
			if (type == e_DLCType_Skin)
				app.vSkinNames.push_back(file.path.c_str());
			++dwFilesProcessed;
		}
	}

	if (pack->getDLCItemsCount(e_DLCType_GameRules) > 0 ||
		pack->getDLCItemsCount(e_DLCType_GameRulesHeader) > 0)
		app.m_gameRules.loadGameRules(pack);

	return true;
#else
	unordered_map<int, EDLCParameterType> parameterMapping;
	unsigned int uiCurrentByte=0;

	// File format defined in the DLC_Creator
	// File format: Version 2
	// unsigned long, version number
	// unsigned long, t = number of parameter types
	// t * DLC_FILE_PARAM structs mapping strings to id's
	// unsigned long, n = number of files
	// n * DLC_FILE_DETAILS describing each file in the pack
	// n * files of the form
	// // unsigned long, p = number of parameters
	// // p * DLC_FILE_PARAM describing each parameter for this file
	// // ulFileSize bytes of data blob of the file added
	unsigned int uiVersion=readUInt32(pbData, false);
	uiCurrentByte+=sizeof(int);

	bool bSwapEndian = false;
	unsigned int uiVersionSwapped = SwapInt32(uiVersion);
	if (uiVersion >= 0 && uiVersion <= CURRENT_DLC_VERSION_NUM) {
	    bSwapEndian = false;
	} else if (uiVersionSwapped >= 0 && uiVersionSwapped <= CURRENT_DLC_VERSION_NUM) {
	    bSwapEndian = true;
	} else {
	    if(pbData!=nullptr) delete [] pbData;
		app.DebugPrintf("Unknown DLC version of %d\n", uiVersion);
		return false;
	}
	pack->SetDataPointer(pbData);
	unsigned int uiParameterCount=readUInt32(&pbData[uiCurrentByte], bSwapEndian);
	uiCurrentByte+=sizeof(int);
	C4JStorage::DLC_FILE_PARAM *pParams = (C4JStorage::DLC_FILE_PARAM *)&pbData[uiCurrentByte];
	bool bXMLVersion = false;
	//DWORD dwwchCount=0;
	for(unsigned int i=0;i<uiParameterCount;i++)
	{
		pParams->dwType = bSwapEndian ? SwapInt32(pParams->dwType) : pParams->dwType;
		pParams->dwWchCount = bSwapEndian ? SwapInt32(pParams->dwWchCount) : pParams->dwWchCount;
		char16_t* wchData = reinterpret_cast<char16_t*>(pParams->wchData);
		if (bSwapEndian) {
		    SwapUTF16Bytes(wchData, pParams->dwWchCount);
		}

		// Map DLC strings to application strings, then store the DLC index mapping to application index
		wstring parameterName(static_cast<WCHAR *>(pParams->wchData));
		EDLCParameterType type = getParameterType(parameterName);
		if( type != e_DLCParamType_Invalid )
		{
			parameterMapping[pParams->dwType] = type;

			if (type == e_DLCParamType_XMLVersion)
			{
				bXMLVersion = true;
			}
		}
		uiCurrentByte+= sizeof(C4JStorage::DLC_FILE_PARAM)+(pParams->dwWchCount*sizeof(WCHAR));
		pParams = (C4JStorage::DLC_FILE_PARAM *)&pbData[uiCurrentByte];
	}
	//ulCurrentByte+=ulParameterCount * sizeof(C4JStorage::DLC_FILE_PARAM);

	if (bXMLVersion)
	{
		uiCurrentByte += sizeof(int);
	}

	unsigned int uiFileCount=readUInt32(&pbData[uiCurrentByte], bSwapEndian);
	uiCurrentByte+=sizeof(int);
	C4JStorage::DLC_FILE_DETAILS *pFile = (C4JStorage::DLC_FILE_DETAILS *)&pbData[uiCurrentByte];

	DWORD dwTemp=uiCurrentByte;
	for(unsigned int i=0;i<uiFileCount;i++)
	{
		pFile->dwWchCount = bSwapEndian ? SwapInt32(pFile->dwWchCount) : pFile->dwWchCount;
		dwTemp+=sizeof(C4JStorage::DLC_FILE_DETAILS)+pFile->dwWchCount*sizeof(WCHAR);
		pFile = (C4JStorage::DLC_FILE_DETAILS *)&pbData[dwTemp];
	}
	PBYTE pbTemp=((PBYTE )pFile);//+ sizeof(C4JStorage::DLC_FILE_DETAILS)*ulFileCount;
	pFile = (C4JStorage::DLC_FILE_DETAILS *)&pbData[uiCurrentByte];

	for(unsigned int i=0;i<uiFileCount;i++)
	{
		pFile->dwType = bSwapEndian ? SwapInt32(pFile->dwType) : pFile->dwType;
		pFile->uiFileSize = bSwapEndian ? SwapInt32(pFile->uiFileSize) : pFile->uiFileSize;
		char16_t* wchFile = reinterpret_cast<char16_t*>(pFile->wchFile);
		if (bSwapEndian) {
		    SwapUTF16Bytes(wchFile, pFile->dwWchCount);
		}

		EDLCType type = static_cast<EDLCType>(pFile->dwType);

		DLCFile *dlcFile = nullptr;
		DLCPack *dlcTexturePack = nullptr;

		if(type == e_DLCType_TexturePack)
		{
			dlcTexturePack = new DLCPack(pack->getName(), pack->getLicenseMask());
		}
		else if(type != e_DLCType_PackConfig)
		{
			dlcFile = pack->addFile(type,(WCHAR *)pFile->wchFile);
		}

		// Params
		uiParameterCount=readUInt32(pbTemp, bSwapEndian);
		pbTemp+=sizeof(int);
		pParams = (C4JStorage::DLC_FILE_PARAM *)pbTemp;
		for(unsigned int j=0;j<uiParameterCount;j++)
		{
			//DLCManager::EDLCParameterType paramType = DLCManager::e_DLCParamType_Invalid;
			pParams->dwType = bSwapEndian ? SwapInt32(pParams->dwType) : pParams->dwType;
			pParams->dwWchCount = bSwapEndian ? SwapInt32(pParams->dwWchCount) : pParams->dwWchCount;
			char16_t* wchData = reinterpret_cast<char16_t*>(pParams->wchData);
			if (bSwapEndian) {
			    SwapUTF16Bytes(wchData, pParams->dwWchCount);
			}

			auto it = parameterMapping.find(pParams->dwType);

			if(it != parameterMapping.end() )
			{
				if(type == e_DLCType_PackConfig)
				{
					pack->addParameter(it->second,(WCHAR *)pParams->wchData);
				}
				else
				{
					if(dlcFile != nullptr) dlcFile->addParameter(it->second,(WCHAR *)pParams->wchData);
					else if(dlcTexturePack != nullptr) dlcTexturePack->addParameter(it->second, (WCHAR *)pParams->wchData);
				}
			}
			pbTemp+=sizeof(C4JStorage::DLC_FILE_PARAM)+(sizeof(WCHAR)*pParams->dwWchCount);
			pParams = (C4JStorage::DLC_FILE_PARAM *)pbTemp;
		}
		//pbTemp+=ulParameterCount * sizeof(C4JStorage::DLC_FILE_PARAM);

		if(dlcTexturePack != nullptr)
		{
			DWORD texturePackFilesProcessed = 0;
			bool validPack = processDLCDataFile(texturePackFilesProcessed,pbTemp,pFile->uiFileSize,dlcTexturePack);
			pack->SetDataPointer(nullptr); // If it's a child pack, it doesn't own the data
			if(!validPack || texturePackFilesProcessed == 0)
			{
				delete dlcTexturePack;
				dlcTexturePack = nullptr;
			}
			else
			{
				pack->addChildPack(dlcTexturePack);

				if(dlcTexturePack->getDLCItemsCount(e_DLCType_Texture) > 0)
				{
					Minecraft::GetInstance()->skins->addTexturePackFromDLC(dlcTexturePack, dlcTexturePack->GetPackId() );
				}
			}
			++dwFilesProcessed;
		}
		else if(dlcFile != nullptr)
		{
			// Data
			dlcFile->addData(pbTemp,pFile->uiFileSize);

			// TODO - 4J Stu Remove the need for this vSkinNames vector, or manage it differently
			switch(pFile->dwType)
			{
			case e_DLCType_Skin:
				app.vSkinNames.push_back((WCHAR *)pFile->wchFile);
				break;
			}

			++dwFilesProcessed;
		}

		// Move the pointer to the start of the next files data;
		pbTemp+=pFile->uiFileSize;
		uiCurrentByte+=sizeof(C4JStorage::DLC_FILE_DETAILS)+pFile->dwWchCount*sizeof(WCHAR);

		pFile=(C4JStorage::DLC_FILE_DETAILS *)&pbData[uiCurrentByte];
	}

	if( pack->getDLCItemsCount(e_DLCType_GameRules) > 0
		|| pack->getDLCItemsCount(e_DLCType_GameRulesHeader) > 0)
	{
		app.m_gameRules.loadGameRules(pack);
	}

	if(pack->getDLCItemsCount(e_DLCType_Audio) > 0)
	{
		//app.m_Audio.loadAudioDetails(pack);
	}
	// TODO Should be able to delete this data, but we can't yet due to how it is added to the Memory textures (MEM_file)

	return true;
#endif
}

DWORD DLCManager::retrievePackIDFromDLCDataFile(const string &path, DLCPack *pack)
{
	DWORD packId = 0;
	wstring wPath = convStringToWstring(path);

#ifdef _WINDOWS64
	string finalPath = StorageManager.GetMountedPath(path.c_str());
	if(finalPath.size() == 0) finalPath = path;
	HANDLE file = CreateFile(finalPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#elif defined(_DURANGO)
	wstring finalPath = StorageManager.GetMountedPath(wPath.c_str());
	if(finalPath.size() == 0) finalPath = wPath;
	HANDLE file = CreateFile(finalPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
	HANDLE file = CreateFile(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#endif
	if( file == INVALID_HANDLE_VALUE )
	{
		return 0;
	}

	DWORD bytesRead,dwFileSize = GetFileSize(file,nullptr);
	PBYTE pbData =  (PBYTE) new BYTE[dwFileSize];
	BOOL bSuccess = ReadFile(file,pbData,dwFileSize,&bytesRead,nullptr);
	if(bSuccess==FALSE)
	{
		// need to treat the file as corrupt, and flag it, so can't call fatal error
		//app.FatalLoadError();
	}
	else
	{
		CloseHandle(file);
	}
	if(bSuccess==FALSE)
	{
		// Corrupt or some other error. In any case treat as corrupt
		app.DebugPrintf("Failed to read %s from DLC content package\n", path.c_str());
		delete [] pbData;
		return 0;
	}
	packId=retrievePackID(pbData, bytesRead, pack);
	delete [] pbData;

	return packId;
}

DWORD DLCManager::retrievePackID(PBYTE pbData, DWORD dwLength, DLCPack *pack)
{
	DWORD packId=0;
	bool bPackIDSet=false;
	unordered_map<int, EDLCParameterType> parameterMapping;
	unsigned int uiCurrentByte=0;

	// File format defined in the DLC_Creator
	// File format: Version 2
	// unsigned long, version number
	// unsigned long, t = number of parameter types
	// t * DLC_FILE_PARAM structs mapping strings to id's
	// unsigned long, n = number of files
	// n * DLC_FILE_DETAILS describing each file in the pack
	// n * files of the form
	// // unsigned long, p = number of parameters
	// // p * DLC_FILE_PARAM describing each parameter for this file
	// // ulFileSize bytes of data blob of the file added
	unsigned int uiVersion=*(unsigned int *)pbData;
	uiCurrentByte+=sizeof(int);

	if(uiVersion < CURRENT_DLC_VERSION_NUM)
	{
		app.DebugPrintf("DLC version of %d is too old to be read\n", uiVersion);
		return 0;
	}
	pack->SetDataPointer(pbData);
	unsigned int uiParameterCount=*(unsigned int *)&pbData[uiCurrentByte];
	uiCurrentByte+=sizeof(int);
	C4JStorage::DLC_FILE_PARAM *pParams = (C4JStorage::DLC_FILE_PARAM *)&pbData[uiCurrentByte];
	for(unsigned int i=0;i<uiParameterCount;i++)
	{
		// Map DLC strings to application strings, then store the DLC index mapping to application index
		wstring parameterName(static_cast<WCHAR *>(pParams->wchData));
		EDLCParameterType type = getParameterType(parameterName);
		if( type != e_DLCParamType_Invalid )
		{
			parameterMapping[pParams->dwType] = type;
		}
		uiCurrentByte+= sizeof(C4JStorage::DLC_FILE_PARAM)+(pParams->dwWchCount*sizeof(WCHAR));
		pParams = (C4JStorage::DLC_FILE_PARAM *)&pbData[uiCurrentByte];
	}

	unsigned int uiFileCount=*(unsigned int *)&pbData[uiCurrentByte];
	uiCurrentByte+=sizeof(int);
	C4JStorage::DLC_FILE_DETAILS *pFile = (C4JStorage::DLC_FILE_DETAILS *)&pbData[uiCurrentByte];

	DWORD dwTemp=uiCurrentByte;
	for(unsigned int i=0;i<uiFileCount;i++)
	{
		dwTemp+=sizeof(C4JStorage::DLC_FILE_DETAILS)+pFile->dwWchCount*sizeof(WCHAR);
		pFile = (C4JStorage::DLC_FILE_DETAILS *)&pbData[dwTemp];
	}
	PBYTE pbTemp=((PBYTE )pFile);
	pFile = (C4JStorage::DLC_FILE_DETAILS *)&pbData[uiCurrentByte];

	for(unsigned int i=0;i<uiFileCount;i++)
	{
		EDLCType type = static_cast<EDLCType>(pFile->dwType);

		// Params
		uiParameterCount=*(unsigned int *)pbTemp;
		pbTemp+=sizeof(int);
		pParams = (C4JStorage::DLC_FILE_PARAM *)pbTemp;
		for(unsigned int j=0;j<uiParameterCount;j++)
		{
			auto it = parameterMapping.find(pParams->dwType);

			if(it != parameterMapping.end() )
			{
				if(type==e_DLCType_PackConfig)
				{
					if(it->second==e_DLCParamType_PackId)
					{				
						wstring wsTemp=static_cast<WCHAR *>(pParams->wchData);
						std::wstringstream ss;
						// 4J Stu - numbered using decimal to make it easier for artists/people to number manually
						ss << std::dec << wsTemp.c_str();
						ss >> packId;
						bPackIDSet=true;
						break;
					}
				}
			}
			pbTemp+=sizeof(C4JStorage::DLC_FILE_PARAM)+(sizeof(WCHAR)*pParams->dwWchCount);
			pParams = (C4JStorage::DLC_FILE_PARAM *)pbTemp;
		}

		if(bPackIDSet) break;
		// Move the pointer to the start of the next files data;
		pbTemp+=pFile->uiFileSize;
		uiCurrentByte+=sizeof(C4JStorage::DLC_FILE_DETAILS)+pFile->dwWchCount*sizeof(WCHAR);

		pFile=(C4JStorage::DLC_FILE_DETAILS *)&pbData[uiCurrentByte];
	}

	parameterMapping.clear();
	return packId;
}
