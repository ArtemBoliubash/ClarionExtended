// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "ClaireonLogCapture.h"

static FCriticalSection LiveCS;
static TArray<FClaireonLogCapture*> Live;

FClaireonLogCapture::FClaireonLogCapture(ELogVerbosity::Type InMinVerbosity)
	: MinVerbosity(InMinVerbosity)
{
	FScopeLock Lock(&LiveCS);
	Live.Add(this);
	GLog->AddOutputDevice(this);
}

FClaireonLogCapture::~FClaireonLogCapture()
{
	FScopeLock Lock(&LiveCS);
	Live.RemoveSingleSwap(this);
	GLog->RemoveOutputDevice(this);
}

void FClaireonLogCapture::DetachAll()
{
	FScopeLock Lock(&LiveCS);
	for (FClaireonLogCapture* Capture : Live)
	{
		GLog->RemoveOutputDevice(Capture);
	}
	Live.Reset();
}

void FClaireonLogCapture::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category)
{
	// Lower numeric value = more severe. Warning=3, Error=2, Fatal=1.
	// Filter out messages less severe than our threshold.
	if (Verbosity > MinVerbosity)
	{
		return;
	}
	// A tool reading an optional field the caller left out warns under LogJson, nothing to act on
	static const FName LogJsonCategory(TEXT("LogJson"));
	if (Category == LogJsonCategory && Verbosity == ELogVerbosity::Warning)
	{
		return;
	}

	FScopeLock Lock(&CaptureCS);

	// Enforce caps
	if (CapturedMessages.Num() >= MaxCapturedMessages || TotalTextBytes >= MaxCapturedTextBytes)
	{
		bCapExceeded = true;
		return;
	}

	FCapturedMessage Message;
	Message.Text = V;
	Message.Verbosity = Verbosity;
	Message.Category = Category;

	TotalTextBytes += Message.Text.Len() * sizeof(TCHAR);
	CapturedMessages.Add(MoveTemp(Message));
}

FString FClaireonLogCapture::GetCapturedOutput() const
{
	FScopeLock Lock(&CaptureCS);

	FString Output;
	for (const FCapturedMessage& Message : CapturedMessages)
	{
		// Label with the message's own verbosity name. The old two-way
		// Error/Warning split was correct only while the floor was Warning; at a
		// Log floor it stamped "[Warning]" on Display and Log lines, which is a
		// silent wrong answer about severity. ::ToString still yields exactly
		// "Error"/"Warning" for the pre-existing cases.
		const TCHAR* VerbosityLabel = ::ToString(Message.Verbosity);
		Output += FString::Printf(TEXT("[%s] %s: %s\n"), VerbosityLabel, *Message.Category.ToString(), *Message.Text);
	}

	if (bCapExceeded)
	{
		Output += TEXT("[...truncated: message cap exceeded]\n");
	}

	return Output;
}

bool FClaireonLogCapture::HasErrors() const
{
	FScopeLock Lock(&CaptureCS);

	for (const FCapturedMessage& Message : CapturedMessages)
	{
		if (Message.Verbosity <= ELogVerbosity::Error)
		{
			return true;
		}
	}
	return false;
}

bool FClaireonLogCapture::HasOutput() const
{
	FScopeLock Lock(&CaptureCS);
	return CapturedMessages.Num() > 0;
}
