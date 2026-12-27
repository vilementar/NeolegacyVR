#pragma once

#include "Common/UI/IUIScene_AbstractContainerMenu.h"
#include "..\Minecraft.World\AbstractContainerMenu.h"

class SimpleContainer;

class IUIScene_WritingBookMenu
{
	public:
		void Init(shared_ptr<ItemInstance> itemInstance);

		IUIScene_WritingBookMenu();

		void SaveChanges(bool signBook);

		std::wstring getCurrentPageText();

		shared_ptr<ItemInstance> OnDoneButtonPress();

		void setCurrentPageText(const std::wstring& newText, int indexOverride = -1);

		void ScrollPageRight();
		void ScrollPageLeft();

		

		shared_ptr<ItemInstance> m_itemInstance;
		ItemInstance* m_itemInstanceCopy = new ItemInstance(0, 0, 0);
		ListTag<Tag>* m_currentPage;
		ListTag<Tag> m_currentPageCopy;
		int m_totalPages = 2;
		int m_currentPageIndex = 0;
		int iRealWidth = 0;

		int iPadLocal;

		bool signing = false;
		bool signedBook = false;

		std::wstring m_bookTitle = L"";
		std::wstring m_label = L"";


	protected:
		virtual void updateTooltips();
};