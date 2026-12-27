#include "stdafx.h"
#include "UI.h"
#include "UIControl.h"

#include "../../../Minecraft.World/StringHelpers.h"
#include "../../../Minecraft.World/JavaMath.h"
#include "../../../Minecraft.World/ArabicShaping.h"

UIControl_Base::UIControl_Base()
{
	m_bLabelChanged = false;
	m_label;
	m_id = 0;
}

bool UIControl_Base::setupControl(UIScene *scene, IggyValuePath *parent, const string &controlName)
{
	bool success = UIControl::setupControl(scene,parent,controlName);

	m_setLabelFunc = registerFastName(L"SetLabel");
	m_initFunc = registerFastName(L"Init");
	m_funcGetH = registerFastName(L"height");
	m_funcGetLabel = registerFastName(L"GetLabel");
	m_funcCheckLabelWidths = registerFastName(L"CheckLabelWidths");

	return success;
}

int UIControl_Base::height() {
	//IggyDataValue result;
	//IggyResult out = IggyPlayerCallMethodRS(m_parentScene->getMovie(), &result, getIggyValuePath(), m_funcGetH, 0, nullptr);
	F64 t;
	IggyValueGetF64RS(getIggyValuePath(), m_funcGetH, nullptr, &t);

	if (t)
	{
		//m_label = wstring((wchar_t*)result.string16.string, result.string16.length);
		return static_cast<S32>(t);
	}
	return -1;
}

void UIControl_Base::tick()
{
	UIControl::tick();

	if ( m_label.needsUpdating() || m_bLabelChanged )
	{
		//app.DebugPrintf("Calling SetLabel - '%ls'\n", m_label.c_str());
		m_bLabelChanged = false;

		// Shape the text before sending to Iggy; m_label stays unshaped for future updates
		wstring shaped = shapeArabicText(m_label.getString());

		IggyDataValue result;
		IggyDataValue value[1];
		value[0].type = IGGY_DATATYPE_string_UTF16;
		IggyStringUTF16 stringVal;

		stringVal.string = (IggyUTF16*) shaped.c_str();
		stringVal.length = (int)shaped.length();
		value[0].string16 = stringVal;

		IggyResult out = IggyPlayerCallMethodRS ( m_parentScene->getMovie() , &result, getIggyValuePath() , m_setLabelFunc , 1 , value );

		m_label.setUpdated();
	}
}

void UIControl_Base::setLabel(UIString label, bool instant, bool force)
{
	if( force || ((!m_label.empty() || !label.empty()) && m_label.compare(label) != 0) ) m_bLabelChanged = true;
	m_label = label;

	if(m_bLabelChanged && instant)
	{
		m_bLabelChanged = false;

		// Shape the text before sending to Iggy; m_label stays unshaped for future updates
		wstring shaped = shapeArabicText(m_label.getString());

		IggyDataValue result;
		IggyDataValue value[1];
		value[0].type = IGGY_DATATYPE_string_UTF16;
		IggyStringUTF16 stringVal;

		stringVal.string = (IggyUTF16*) shaped.c_str();
		stringVal.length = (int)shaped.length();
		value[0].string16 = stringVal;

		IggyResult out = IggyPlayerCallMethodRS ( m_parentScene->getMovie() , &result, getIggyValuePath() , m_setLabelFunc , 1 , value );
	}
}

const wchar_t* UIControl_Base::getLabel()
{
	IggyDataValue result;
	IggyResult out = IggyPlayerCallMethodRS(m_parentScene->getMovie(), &result, getIggyValuePath(), m_funcGetLabel, 0, nullptr);

	if(result.type == IGGY_DATATYPE_string_UTF16)
	{
		m_label = wstring((wchar_t *)result.string16.string, result.string16.length);
	}

	return m_label.c_str();
}

void UIControl_Base::setAllPossibleLabels(int labelCount, wchar_t labels[][256])
{
	IggyDataValue result;
	IggyDataValue *value = new IggyDataValue[labelCount];
	IggyStringUTF16 * stringVal = new IggyStringUTF16[labelCount];
	std::vector<std::vector<char16_t>> utf16Labels(labelCount);

	for(unsigned int i = 0; i < labelCount; ++i)
	{
		for (const wchar_t *src = labels[i]; *src; ++src)
		{
			uint32_t codePoint = static_cast<uint32_t>(*src);
			if (codePoint <= 0xFFFF)
			{
				utf16Labels[i].push_back(static_cast<char16_t>(codePoint));
			}
			else if (codePoint <= 0x10FFFF)
			{
				codePoint -= 0x10000;
				utf16Labels[i].push_back(static_cast<char16_t>(0xD800 + (codePoint >> 10)));
				utf16Labels[i].push_back(static_cast<char16_t>(0xDC00 + (codePoint & 0x3FF)));
			}
		}
		stringVal[i].string = reinterpret_cast<IggyUTF16 *>(utf16Labels[i].data());
		stringVal[i].length = static_cast<S32>(utf16Labels[i].size());
		value[i].type = IGGY_DATATYPE_string_UTF16;
		value[i].string16 = stringVal[i];
	}

	IggyResult out = IggyPlayerCallMethodRS ( m_parentScene->getMovie() , &result, getIggyValuePath() , m_funcCheckLabelWidths , labelCount , value );

	delete [] value;
	delete [] stringVal;
}

bool UIControl_Base::hasFocus()
{
	return m_parentScene->controlHasFocus( this );
}
