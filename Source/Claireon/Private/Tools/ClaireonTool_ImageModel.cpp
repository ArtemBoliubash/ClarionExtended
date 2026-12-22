// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTool_ImageModel.h"
#include "Tools/ClaireonImageModel.h"
#include "Tools/FToolSchemaBuilder.h"

FString ClaireonTool_ImageModelSetup::GetDescription() const
{
	return TEXT("State of the local image model behind image_generate and imagine(...) of texture_apply_script: its files, their size, source and licence. It runs on this computer without an account. "
				"action='download' gets the missing files in the background, about 9 GB. Show the user the list first and pass user_agreed=true only after a clear yes. Ask again for the progress. "
				"action='stop' ends a download or a picture, a later download goes on from there.");
}

TSharedPtr<FJsonObject> ClaireonTool_ImageModelSetup::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("action"), TEXT("status, download or stop. Default: status"));
	S.AddBoolean(TEXT("user_agreed"), TEXT("The user said yes to this download"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_ImageModelSetup::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Action = TEXT("status");
	bool bAgreed = false;
	Arguments->TryGetStringField(TEXT("action"), Action);
	Arguments->TryGetBoolField(TEXT("user_agreed"), bAgreed);
	FClaireonImageModel& Model = FClaireonImageModel::Get();
	FString Error;
	if (Action == TEXT("stop"))
	{
		Model.Stop();
	}
	else if (Action == TEXT("download"))
	{
		if (!bAgreed)
		{
			return MakeErrorResult(TEXT("the user has to agree to the download first. ") + Model.Describe());
		}
		if (!FClaireonImageModel::IsReady() && !Model.StartDownload(Error))
		{
			return MakeErrorResult(Error);
		}
	}
	else if (Action != TEXT("status"))
	{
		return MakeErrorResult(FString::Printf(TEXT("action '%s' is not status, download or stop"), *Action));
	}
	return MakeSuccessResult(MakeShared<FJsonObject>(), Model.Describe());
}

FString ClaireonTool_ImageGenerate::GetDescription() const
{
	return TEXT("Draw a picture from a description with the local image model and save it as a PNG, the path is in data.file. The same words, size and seed give the same picture at once. "
				"tile=true makes it repeat without a seam. texture_apply_script makes assets of it: imagine(\"mossy stone wall, top down, even light\", seed=1). "
				"When it answers that the picture is still being drawn, call it again. Use it when the user asks for a generated picture or texture. image_model_setup tells if the model is there.");
}

TSharedPtr<FJsonObject> ClaireonTool_ImageGenerate::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("prompt"), TEXT("What to draw, English works best"), true);
	S.AddString(TEXT("size"), TEXT("'1024' or '1280x720', 256 to 2048. Default: 1024"));
	S.AddInteger(TEXT("seed"), TEXT("Another number gives another picture. Default: 1"));
	S.AddBoolean(TEXT("tile"), TEXT("The picture repeats without a seam. Default: false"));
	S.AddNumber(TEXT("wait"), TEXT("Seconds to wait for it, the editor stands still meanwhile, up to 50. Default: 40"));
	return S.Build();
}

IClaireonTool::FToolResult ClaireonTool_ImageGenerate::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FClaireonImageModel::FRequest Request;
	FString Size;
	double Wait = 40.0;
	Arguments->TryGetStringField(TEXT("prompt"), Request.Prompt);
	Arguments->TryGetStringField(TEXT("size"), Size);
	Arguments->TryGetNumberField(TEXT("seed"), Request.Seed);
	Arguments->TryGetBoolField(TEXT("tile"), Request.bTile);
	Arguments->TryGetNumberField(TEXT("wait"), Wait);
	Request.Prompt.TrimStartAndEndInline();
	if (Request.Prompt.IsEmpty())
	{
		return MakeErrorResult(TEXT("the prompt is empty"));
	}
	TArray<FString> Numbers;
	Size.ParseIntoArray(Numbers, TEXT("x"));
	if (Numbers.Num())
	{
		Request.Width = FCString::Atoi(*Numbers[0]);
		Request.Height = FCString::Atoi(*Numbers.Last());
	}
	if (Numbers.Num() > 2 || FMath::Min(Request.Width, Request.Height) < 256 || FMath::Max(Request.Width, Request.Height) > 2048)
	{
		return MakeErrorResult(FString::Printf(TEXT("size '%s' is not like '1024' or '1280x720', 256 to 2048"), *Size));
	}
	// The model works in blocks
	Request.Width = FMath::RoundToInt(Request.Width / 16.0f) * 16;
	Request.Height = FMath::RoundToInt(Request.Height / 16.0f) * 16;
	FString File;
	FString Error;
	if (!FClaireonImageModel::Get().Draw(Request, FMath::Clamp(Wait, 0.0, 50.0), File, Error))
	{
		return MakeErrorResult(Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("file"), File);
	return MakeSuccessResult(Data, FString::Printf(TEXT("%dx%d: %s"), Request.Width, Request.Height, *File));
}
