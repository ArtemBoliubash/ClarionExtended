// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_AssetPreview.h"
#include "Tools/ClaireonPreviewStage.h"
#include "Tools/FToolSchemaBuilder.h"
#include "AssetCompilingManager.h"
#include "Editor.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Materials/Material.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

FString ClaireonTool_AssetPreview::GetDescription() const
{
	return TEXT("Take a picture of an asset and save it as a PNG to look at: materials and instances, Niagara systems, static and skeletal meshes, animations, textures and Actor Blueprints. "
				"'times' = \"0.2, 0.5, 1\" gives one picture per second of an effect, an animation or a moving material, 'views' = \"-135 -20; 45 -20\" one per 'yaw pitch' of the camera, all go into one sheet: "
				"a row per view, a column per time. A texture with alpha shows it in a second cell. Use it when the user asks to see an asset or to check how it looks. Read-only, immediate.");
}

TSharedPtr<FJsonObject> ClaireonTool_AssetPreview::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Asset to look at"), true);
	S.AddString(TEXT("times"), TEXT("Seconds, up to 16. Default: 0, for an effect 0.25, 0.5, 1, 2"));
	S.AddString(TEXT("views"), TEXT("Directions of the camera as 'yaw pitch', separated by ';', up to 8"));
	S.AddString(TEXT("shape"), TEXT("What a material is put on: sphere, cube, plane, cylinder or the path of a static mesh. Default: sphere"));
	S.AddString(TEXT("background"), TEXT("black, grey or sky. Default: black for effects, grey for the rest"));
	S.AddNumber(TEXT("zoom"), TEXT("2 is twice as close. Default: 1"));
	S.AddInteger(TEXT("size"), TEXT("Pixels of one cell, 64 to 2048. Default: 512, 320 when there are several"));
	return S.Build();
}

bool ClaireonTool_AssetPreview::WaitForCompiling(const double Seconds)
{
	const double End = FPlatformTime::Seconds() + Seconds;
	while (FAssetCompilingManager::Get().GetNumRemainingAssets() > 0)
	{
		if (FPlatformTime::Seconds() > End)
		{
			return false;
		}
		FAssetCompilingManager::Get().ProcessAsyncTasks();
		FPlatformProcess::Sleep(0.01f);
	}
	return true;
}

bool ClaireonTool_AssetPreview::ShootTexture(UObject* Asset, const int32 Size, TArray<FImage>& OutCells, FString& OutNote)
{
	FImage Source;
	UTexture2D* Texture = Cast<UTexture2D>(Asset);
	const bool bRead = Texture ? FImageUtils::GetTexture2DSourceImage(Texture, Source) : FImageUtils::GetRenderTargetImage(Cast<UTextureRenderTarget2D>(Asset), Source);
	if (!bRead)
	{
		return false;
	}
	OutNote = FString::Printf(TEXT("%dx%d, %s"), Source.SizeX, Source.SizeY, Source.GammaSpace == EGammaSpace::Linear ? TEXT("linear") : TEXT("sRGB"));
	const bool bGrey = ERawImageFormat::NumChannels(Source.Format) == 1;
	const double Scale = FMath::Min(1.0, static_cast<double>(Size) / FMath::Max(Source.SizeX, Source.SizeY));
	FImage Small;
	FImageCore::ResizeImageAllocDest(Source, Small, FMath::Max(1, FMath::RoundToInt(Source.SizeX * Scale)), FMath::Max(1, FMath::RoundToInt(Source.SizeY * Scale)), ERawImageFormat::BGRA8, Source.GammaSpace == EGammaSpace::Linear ? EGammaSpace::Linear : EGammaSpace::sRGB);

	FImage Color;
	Color.Init(Size, Size, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	FImage Alpha = Color;
	uint8 Lowest = 255;
	for (int32 Y = 0; Y < Small.SizeY; ++Y)
	{
		for (int32 X = 0; X < Small.SizeX; ++X)
		{
			FColor Pixel = Small.AsBGRA8()[Y * Small.SizeX + X];
			Lowest = FMath::Min(Lowest, Pixel.A);
			Alpha.AsBGRA8()[Y * Size + X] = FColor(Pixel.A, Pixel.A, Pixel.A, 255);
			Pixel.A = 255;
			Color.AsBGRA8()[Y * Size + X] = Pixel;
		}
	}
	OutCells.Add(MoveTemp(Color));
	if (Lowest < 255 && !bGrey)
	{
		OutNote += TEXT(", the second cell is its alpha");
		OutCells.Add(MoveTemp(Alpha));
	}
	return true;
}

bool ClaireonTool_AssetPreview::ShootFlatMaterial(UObject* Asset, const int32 Size, FImage& OutImage)
{
	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Target->InitCustomFormat(Size, Size, PF_B8G8R8A8, false);
	Target->UpdateResourceImmediate(true);
	UKismetRenderingLibrary::DrawMaterialToRenderTarget(GEditor->GetEditorWorldContext().World(), Target, Cast<UMaterialInterface>(Asset));
	return FImageUtils::GetRenderTargetImage(Target, OutImage);
}

IClaireonTool::FToolResult ClaireonTool_AssetPreview::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString AssetPath;
	FString Times;
	FString Views;
	FString Shape;
	FString Background;
	double Zoom = 0.0;
	int32 Size = 0;
	Arguments->TryGetStringField(TEXT("asset_path"), AssetPath);
	Arguments->TryGetStringField(TEXT("times"), Times);
	Arguments->TryGetStringField(TEXT("views"), Views);
	Arguments->TryGetStringField(TEXT("shape"), Shape);
	Arguments->TryGetStringField(TEXT("background"), Background);
	Arguments->TryGetNumberField(TEXT("zoom"), Zoom);
	Arguments->TryGetNumberField(TEXT("size"), Size);

	UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath);
	if (const UPackage* Package = Cast<UPackage>(Asset))
	{
		Asset = Package->FindAssetInPackage();
	}
	if (!Asset)
	{
		return MakeErrorResult(FString::Printf(TEXT("there is no asset '%s'"), *AssetPath));
	}
	if (!Background.IsEmpty() && Background != TEXT("black") && Background != TEXT("grey") && Background != TEXT("sky"))
	{
		return MakeErrorResult(FString::Printf(TEXT("background '%s' is not black, grey or sky"), *Background));
	}
	if (!FApp::CanEverRender())
	{
		return MakeErrorResult(TEXT("this editor runs without rendering"));
	}

	const bool bEffect = Asset->GetClass()->GetName() == TEXT("NiagaraSystem");
	TArray<float> Seconds;
	TArray<FString> Parts;
	(Times.IsEmpty() ? FString(bEffect ? TEXT("0.25,0.5,1,2") : TEXT("0")) : Times).ParseIntoArray(Parts, TEXT(","));
	for (const FString& Part : Parts)
	{
		const FString Text = Part.TrimStartAndEnd();
		if (!Text.IsNumeric() || FCString::Atof(*Text) < 0.0f)
		{
			return MakeErrorResult(FString::Printf(TEXT("time '%s' is not a number of seconds"), *Text));
		}
		Seconds.Add(FCString::Atof(*Text));
	}
	TArray<FRotator> Directions;
	Views.ParseIntoArray(Parts, TEXT(";"));
	for (const FString& Part : Parts)
	{
		TArray<FString> Angles;
		Part.Replace(TEXT(","), TEXT(" ")).ParseIntoArrayWS(Angles);
		if (Angles.Num() != 2 || !Angles[0].IsNumeric() || !Angles[1].IsNumeric())
		{
			return MakeErrorResult(FString::Printf(TEXT("view '%s' is not 'yaw pitch', like '45 -20'"), *Part));
		}
		Directions.Add(FRotator(FCString::Atof(*Angles[1]), FCString::Atof(*Angles[0]), 0.0f));
	}
	if (Seconds.IsEmpty() || Seconds.Num() > 16 || Directions.Num() > 8)
	{
		return MakeErrorResult(TEXT("a sheet has 1 to 16 times and up to 8 views"));
	}
	Seconds.Sort();
	Size = FMath::Clamp(Size > 0 ? Size : Seconds.Num() * Directions.Num() > 1 || Seconds.Num() > 1 ? 320 : 512, 64, 2048);
	const bool bReady = WaitForCompiling(40.0);

	TArray<FImage> Cells;
	FString Note;
	int32 Columns = Seconds.Num();
	const UMaterialInterface* Material = Cast<UMaterialInterface>(Asset);
	const EMaterialDomain Domain = Material ? Material->GetMaterial()->MaterialDomain.GetValue() : MD_Surface;
	if (Asset->IsA<UTexture2D>() || Asset->IsA<UTextureRenderTarget2D>())
	{
		if (!ShootTexture(Asset, Size, Cells, Note))
		{
			return MakeErrorResult(TEXT("the texture has no source to read"));
		}
		Columns = Cells.Num();
	}
	else if (Domain == MD_UI || Domain == MD_PostProcess)
	{
		if (!ShootFlatMaterial(Asset, Size, Cells.AddDefaulted_GetRef()))
		{
			return MakeErrorResult(TEXT("the material could not be drawn"));
		}
		Columns = 1;
	}
	else
	{
		FClaireonPreviewStage Stage;
		FString Error;
		if (!Stage.Open(Asset, Shape, Background, Error))
		{
			return MakeErrorResult(Error);
		}
		if (Directions.IsEmpty())
		{
			Directions.Add(Stage.DefaultView);
		}
		const bool bFit = Zoom <= 0.0;
		Zoom = bFit ? Stage.DefaultZoom : Zoom;
		// All cells have the same camera, so growth and motion can be seen
		FBox Box(ForceInit);
		for (const float Time : Seconds)
		{
			Stage.SetTime(Time);
			Box += Stage.GetBounds();
		}
		// The first look asks for the shaders that nobody needed before
		FImage First;
		Stage.Shoot(Box, Directions[0], Zoom, 64, First);
		if (FAssetCompilingManager::Get().GetNumRemainingAssets() > 0 && !WaitForCompiling(40.0))
		{
			Note = TEXT("shaders are still compiling, ask again for the final look");
		}
		Stage.LoadTextures();
		// The bounds of an effect are often a guess, so the camera goes where the light is
		for (int32 Try = 0; Try < 6 && bFit && bEffect && Background != TEXT("grey") && Background != TEXT("sky"); ++Try)
		{
			int32 Reach = 0;
			for (const float Time : Seconds)
			{
				Stage.SetTime(Time);
				Stage.Shoot(Box, Directions[0], Zoom, 64, First);
				First.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
				for (int32 Pixel = 0; Pixel < 64 * 64; ++Pixel)
				{
					const FColor Color = First.AsBGRA8()[Pixel];
					Reach = FMath::Max3<int32>(Color.R, Color.G, Color.B) < 12 ? Reach : FMath::Max3(Reach, FMath::Abs(Pixel % 64 - 32), FMath::Abs(Pixel / 64 - 32));
				}
			}
			if (Reach == 0 || (Reach > 22 && Reach < 31))
			{
				Note = Reach == 0 ? TEXT("nothing is visible") : Note;
				break;
			}
			Zoom *= Reach >= 31 ? 0.5 : 27.0 / Reach;
		}
		Cells.SetNum(Seconds.Num() * Directions.Num());
		for (int32 Column = 0; Column < Seconds.Num(); ++Column)
		{
			Stage.SetTime(Seconds[Column]);
			for (int32 Row = 0; Row < Directions.Num(); ++Row)
			{
				if (!Stage.Shoot(Box, Directions[Row], Zoom, Size, Cells[Row * Seconds.Num() + Column]))
				{
					return MakeErrorResult(TEXT("the picture could not be read back"));
				}
			}
		}
		const FVector BoxSize = Box.GetSize();
		Note += FString::Printf(TEXT("%s%.0f x %.0f x %.0f units"), Note.IsEmpty() ? TEXT("") : TEXT(", "), BoxSize.X, BoxSize.Y, BoxSize.Z);
	}
	if (!bReady)
	{
		Note += TEXT(", other assets are still compiling");
	}

	// A single row wraps to a sheet that is easy to look at
	if (Cells.Num() == Columns && Columns > 4)
	{
		Columns = FMath::CeilToInt(FMath::Sqrt(static_cast<float>(Columns)));
	}
	const int32 Rows = FMath::DivideAndRoundUp(Cells.Num(), Columns);
	FImage Sheet;
	Sheet.Init(Columns * (Size + 2) - 2, Rows * (Size + 2) - 2, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	for (FColor& Pixel : Sheet.AsBGRA8())
	{
		Pixel = FColor(90, 90, 90, 255);
	}
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		Cells[Index].ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		for (int32 Y = 0; Y < Size; ++Y)
		{
			FMemory::Memcpy(&Sheet.AsBGRA8()[(Index / Columns * (Size + 2) + Y) * Sheet.SizeX + Index % Columns * (Size + 2)], &Cells[Index].AsBGRA8()[Y * Size], Size * sizeof(FColor));
		}
	}
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots") / FString::Printf(TEXT("Preview_%s_%s.png"), *Asset->GetName(), *FDateTime::Now().ToString(TEXT("%H%M%S%s"))));
	if (!FImageUtils::SaveImageByExtension(*File, Sheet))
	{
		return MakeErrorResult(FString::Printf(TEXT("cannot write %s"), *File));
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("file"), File);
	return MakeSuccessResult(Data, FString::Printf(TEXT("%s: %d cell(s), %s"), *Asset->GetName(), Cells.Num(), *Note));
}
