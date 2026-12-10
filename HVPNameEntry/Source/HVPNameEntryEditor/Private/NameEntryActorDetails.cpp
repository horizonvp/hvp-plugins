#include "NameEntryActorDetails.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"

TSharedRef<IDetailCustomization> FNameEntryActorDetails::MakeInstance()
{
	return MakeShared<FNameEntryActorDetails>();
}

void FNameEntryActorDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	// ECategoryPriority::Important places these right after Transform and above the component
	// categories. The sort order keeps the Important base (x1000), so the list's order applies
	// without jumping above Transform.
	static const FName Categories[] =
	{
		TEXT("Name Entry|Debug"),
		TEXT("Name Entry"),
		TEXT("Name Entry|Appearance"),
		TEXT("Name Entry|Letters"),
		TEXT("Name Entry|Keyboard"),
		TEXT("Name Entry|Entry Bar"),
		TEXT("Name Entry|Buttons"),
		TEXT("Name Entry|Panels"),
		TEXT("Name Entry|Interaction"),
	};
	int32 Order = 0;
	for (const FName& Category : Categories)
	{
		DetailBuilder
			.EditCategory(Category, FText::GetEmpty(), ECategoryPriority::Important)
			.SetSortOrder(int32(ECategoryPriority::Important) * 1000 + Order++);
	}
}
