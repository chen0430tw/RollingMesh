// Minimal precompiled-header shim for standalone DirectXTK::SimpleMath build.
//
// The upstream DirectXTK ships a heavyweight pch.h tied to its full D3D11
// codepath. RME only consumes SimpleMath, so this shim only pulls in the bare
// minimum needed by SimpleMath.cpp (Win32 RECT comes from <windows.h>).

#pragma once

#include <windows.h>
