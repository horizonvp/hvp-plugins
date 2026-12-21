#include "ShapedVolumeComponentDetails.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"

TSharedRef<IDetailCustomization> FShapedVolumeComponentDetails::MakeInstance()
{
	return MakeShared<FShapedVolumeComponentDetails>();
}

void FShapedVolumeComponentDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	// ECategoryPriority::Important places these right after Transform; the sort order keeps the
	// Important base (x1000), so the list's order applies without jumping above Transform.
	static const FName Categories[] =
	{
		TEXT("Shaped Volume Debug"),
		TEXT("Shaped Volume"),
		TEXT("Shaped Volume|Segments"),
		TEXT("Shaped Volume|Debug"),
	};
	int32 Order = 0;
	for (const FName& Category : Categories)
	{
		DetailBuilder
			.EditCategory(Category, FText::GetEmpty(), ECategoryPriority::Important)
			.SetSortOrder(int32(ECategoryPriority::Important) * 1000 + Order++);
	}
}
