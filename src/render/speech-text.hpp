#pragma once

#include <sim/communication-content.hpp>

#include <string_view>

// -----------------------------------------------------------------------------
// -- speech text
// -----------------------------------------------------------------------------
// what spoken communication looks like on screen

namespace csim
{
	// returns a short line standing in for the communication
	[[nodiscard]]
	auto render_speech_text(CommunicationKind const kind) -> std::string_view;
}
