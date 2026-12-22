// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_TextureText.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonTextureScript.h"
#include "Tools/FToolSchemaBuilder.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "UObject/MetaData.h"

FString ClaireonTool_TextureApplyScript::GetDescription() const
{
	return TEXT("Make textures from lines of patterns and math, all patterns tile. Lines: 'size 1024' or 'size 2048x1024', 'name = value' keeps a step, '/Game/Folder/T_Wall_D = value' makes or updates a texture, "
				"'\"C:/Folder/Wall.png\" = value' writes a file. ' as color', 'normal', 'mask', 'grey', 'height' or 'ui' at the end says what it is for, without it the ending of the name does (_D, _N, _ORM, _R, _H). "
				"Values: numbers, colors like #8a7a5a, + - * / ^, channels like a.r or a.rgb, 'x', 'y', 'radius', 'angle' of the pixel (0..1) and functions, named values are allowed: noise(8, seed=3). "
				"'frames 8x8' makes a flipbook, 't' goes from 0 to 1 over its frames and noise(6, phase=t) loops. Lengths are parts of the width. "
				"tool_search(name='texture_apply_script') lists the functions. asset_preview shows the result. Immediate, non-session.");
}

FString ClaireonTool_TextureApplyScript::GetPatterns() const
{
	return TEXT("Functions: ") + FClaireonTextureScript::Help() + TEXT("\nExample:\nsize 1024\nstone = bricks(4, 8) * (0.7 + 0.3 * brick_id(4, 8))\nheight = stone * 0.8 + noise(16, 6) * 0.2\n"
		"/Game/Textures/T_Wall_D = ramp(height, #1c1a18, 0.3, #5c5248, #a09078)\n/Game/Textures/T_Wall_N = normal(height, 2)\n/Game/Textures/T_Wall_ORM = rgb(ao(height), 0.95 - 0.3 * height, 0)");
}

TSharedPtr<FJsonObject> ClaireonTool_TextureApplyScript::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("script"), TEXT("Lines to run"), true);
	S.AddBoolean(TEXT("replace"), TEXT("Allow to write over a texture that was not made by this tool. Default: false"));
	S.AddBoolean(TEXT("save"), TEXT("Save the textures. Default: false"));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only run the script, make nothing. Default: false"));
	return S.Build();
}

FString ClaireonTool_TextureApplyScript::KindOf(const FString& Path, const FString& Kind, const int32 Channels)
{
	if (!Kind.IsEmpty())
	{
		return Kind;
	}
	FString Ending;
	FPaths::GetBaseFilename(Path).Split(TEXT("_"), nullptr, &Ending, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	Ending.ToUpperInline();
	const auto Is = [&Ending](const TArray<FString>& Endings) { return Endings.Contains(Ending); };
	if (Is({TEXT("N"), TEXT("NRM"), TEXT("NORMAL")}))
	{
		return TEXT("normal");
	}
	if (Is({TEXT("H"), TEXT("HEIGHT"), TEXT("DISP")}))
	{
		return TEXT("height");
	}
	const bool bMask = Is({TEXT("ORM"), TEXT("ARM"), TEXT("RMA"), TEXT("M"), TEXT("MASK"), TEXT("R"), TEXT("AO"), TEXT("ROUGHNESS"), TEXT("METALLIC")});
	return Channels == 1 ? TEXT("grey") : bMask ? TEXT("mask") : TEXT("color");
}

IClaireonTool::FToolResult ClaireonTool_TextureApplyScript::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Script;
	bool bReplace = false;
	bool bSave = false;
	bool bDryRun = false;
	Arguments->TryGetStringField(TEXT("script"), Script);
	Arguments->TryGetBoolField(TEXT("replace"), bReplace);
	Arguments->TryGetBoolField(TEXT("save"), bSave);
	Arguments->TryGetBoolField(TEXT("dry_run"), bDryRun);

	FClaireonTextureScript Textures;
	FString Error;
	if (!Textures.Run(Script, Error))
	{
		return MakeErrorResult(Error);
	}
	// Everything is checked before the first asset changes
	TArray<UTexture2D*> Known;
	for (FClaireonTextureScript::FOutput& Output : Textures.Outputs)
	{
		Output.Kind = KindOf(Output.Path, Output.Kind, Output.Value.Channels);
		UTexture2D*& Texture = Known.Add_GetRef(nullptr);
		if (!TArray<FString>({TEXT("color"), TEXT("normal"), TEXT("mask"), TEXT("grey"), TEXT("height"), TEXT("ui")}).Contains(Output.Kind))
		{
			return MakeErrorResult(FString::Printf(TEXT("'as %s' of %s is not color, normal, mask, grey, height or ui"), *Output.Kind, *Output.Path));
		}
		if (!Output.Path.StartsWith(TEXT("/")))
		{
			const FString Extension = FPaths::GetExtension(Output.Path).ToLower();
			if (Extension != TEXT("png") && Extension != TEXT("tga") && Extension != TEXT("exr"))
			{
				return MakeErrorResult(FString::Printf(TEXT("'%s' is neither an asset path like /Game/Textures/T_Wall nor a png, tga or exr file"), *Output.Path));
			}
			continue;
		}
		FText Reason;
		if (!FPackageName::IsValidLongPackageName(Output.Path, false, &Reason))
		{
			return MakeErrorResult(FString::Printf(TEXT("'%s' is no asset path: %s"), *Output.Path, *Reason.ToString()));
		}
		UObject* Asset = LoadObject<UObject>(nullptr, *(Output.Path + TEXT(".") + FPackageName::GetShortName(Output.Path)), nullptr, LOAD_NoWarn | LOAD_Quiet);
		Texture = Cast<UTexture2D>(Asset);
		if (Asset && (!Texture || (!bReplace && !Asset->GetPackage()->GetMetaData().HasValue(Asset, TEXT("ClarionScript")))))
		{
			return MakeErrorResult(FString::Printf(TEXT("%s exists and was not made by a script%s"), *Output.Path, Texture ? TEXT(", replace=true writes over it") : TEXT(", it is no texture")));
		}
	}

	FString Status;
	const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "TextureScript", "[Claireon] Texture Script"), !bDryRun);
	for (int32 Index = 0; Index < Textures.Outputs.Num(); ++Index)
	{
		const FClaireonTextureScript::FOutput& Output = Textures.Outputs[Index];
		const bool bColor = Output.Kind == TEXT("color") || Output.Kind == TEXT("ui");
		const bool bHeight = Output.Kind == TEXT("height");
		Status += FString::Printf(TEXT("%s%s %s"), Status.IsEmpty() ? TEXT("") : TEXT(", "), *FPaths::GetBaseFilename(Output.Path), *Output.Kind);
		if (bDryRun)
		{
			continue;
		}
		FImage Image;
		Image.Init(Textures.Width, Textures.Height, bHeight ? ERawImageFormat::G16 : Output.Kind == TEXT("grey") ? ERawImageFormat::G8 : ERawImageFormat::BGRA8, bColor ? EGammaSpace::sRGB : EGammaSpace::Linear);
		for (int64 Pixel = 0; Pixel < Image.GetNumPixels(); ++Pixel)
		{
			const auto Byte = [&Output, Pixel](const int32 Channel) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Output.Value.At(Pixel, Channel) * 255.0f), 0, 255)); };
			if (bHeight)
			{
				Image.AsG16()[Pixel] = FMath::Clamp(FMath::RoundToInt(Output.Value.At(Pixel, 0) * 65535.0f), 0, 65535);
			}
			else if (Image.Format == ERawImageFormat::G8)
			{
				Image.AsG8()[Pixel] = Byte(0);
			}
			else
			{
				Image.AsBGRA8()[Pixel] = FColor(Byte(0), Byte(1), Byte(2), Output.Value.Channels == 4 ? Byte(3) : 255);
			}
		}
		if (!Output.Path.StartsWith(TEXT("/")))
		{
			if (!FImageUtils::SaveImageByExtension(*Output.Path, Image))
			{
				return MakeErrorResult(FString::Printf(TEXT("cannot write %s"), *Output.Path));
			}
			continue;
		}
		UTexture2D* Texture = Known[Index];
		const bool bNew = !Texture;
		if (bNew)
		{
			Texture = NewObject<UTexture2D>(CreatePackage(*Output.Path), *FPackageName::GetShortName(Output.Path), RF_Public | RF_Standalone | RF_Transactional);
			Known[Index] = Texture;
		}
		else
		{
			Texture->Modify();
		}
		Texture->PreEditChange(nullptr);
		Texture->Source.Init(Image);
		Texture->SRGB = bColor;
		Texture->CompressionSettings = Output.Kind == TEXT("normal") ? TC_Normalmap : Output.Kind == TEXT("mask") ? TC_Masks : Output.Kind == TEXT("ui") ? TC_EditorIcon : bColor ? TC_Default : TC_Grayscale;
		if (bNew)
		{
			Texture->LODGroup = Output.Kind == TEXT("normal") ? TEXTUREGROUP_WorldNormalMap : Output.Kind == TEXT("ui") ? TEXTUREGROUP_UI : TEXTUREGROUP_World;
			Texture->MipGenSettings = Output.Kind == TEXT("ui") ? TMGS_NoMipmaps : TMGS_FromTextureGroup;
		}
		Texture->PostEditChange();
		Texture->GetPackage()->GetMetaData().SetValue(Texture, TEXT("ClarionScript"), *Script);
		Texture->MarkPackageDirty();
		if (bNew)
		{
			FAssetRegistryModule::AssetCreated(Texture);
		}
	}
	Status = FString::Printf(TEXT("%s%dx%d: %s"), bDryRun ? TEXT("dry run ok, ") : TEXT("made "), Textures.Width, Textures.Height, *Status);
	if (!FMath::IsPowerOfTwo(Textures.Width) || !FMath::IsPowerOfTwo(Textures.Height))
	{
		Status += TEXT(", no mip levels because the size is no power of two");
	}
	for (UTexture2D* Texture : Known)
	{
		if (Texture && bSave && !bDryRun && !ClaireonAssetUtils::SaveAsset(Texture, Error))
		{
			Status += FString::Printf(TEXT(", %s NOT saved: %s"), *Texture->GetName(), *Error);
		}
	}
	return MakeSuccessResult(MakeShared<FJsonObject>(), Status);
}

FString ClaireonTool_TextureGetText::GetDescription() const
{
	return TEXT("Read the script a texture was made with by texture_apply_script, change it and run it again to change the texture. asset_preview shows any texture. Read-only.");
}

TSharedPtr<FJsonObject> ClaireonTool_TextureGetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Texture to read"), true);
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_TextureGetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	const FString Name = Path.Contains(TEXT(".")) ? Path : Path + TEXT(".") + FPackageName::GetShortName(Path);
	const UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Name, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Texture)
	{
		return MakeErrorResult(FString::Printf(TEXT("there is no texture '%s'"), *Path));
	}
	const FString* Script = Texture->GetPackage()->GetMetaData().FindValue(Texture, TEXT("ClarionScript"));
	if (!Script)
	{
		return MakeErrorResult(FString::Printf(TEXT("%s was not made by a script, load(\"%s\") reads it in one"), *Texture->GetName(), *Path));
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), *Script);
	return MakeSuccessResult(Data, FString::Printf(TEXT("Script of %s"), *Texture->GetName()));
}
