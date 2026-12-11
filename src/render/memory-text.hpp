#pragma once

#include <sim/communication-content.hpp>
#include <sim/memory-event.hpp>
#include <sim/memory-persona.hpp>
#include <sim/memory-report.hpp>
#include <sim/memory-tie.hpp>

#include <entt/entity/registry.hpp>

#include <string>
#include <string_view>

// -----------------------------------------------------------------------------
// -- memory text
// -----------------------------------------------------------------------------
// what memories and the events behind them look like on screen

namespace csim
{
	// returns what is known of how someone looks, such as "a tall young stranger
	//   with red hair in blue"
	[[nodiscard]]
	auto render_traits_text(CharacterTraits const & traits) -> std::string;

	// returns how a persona is known, by name or as a numbered stranger
	[[nodiscard]]
	auto render_memory_persona_text(
		MemoryPersonaTable const & table,
		MemoryPersona const persona
	) -> std::string;

	// returns what a subject is called, a person or a place
	[[nodiscard]]
	auto render_memory_subject_text(
		MemoryPersonaTable const & table,
		MemorySubject const subject
	) -> std::string;

	// returns the action as it fits between two people, such as "argued with"
	[[nodiscard]]
	auto render_memory_action_text(
		MemoryAction const action
	) -> std::string_view;

	// returns what someone believes happened, such as "Wren argued with me"
	[[nodiscard]]
	auto render_memory_claim_text(
		MemoryClaim const & claim,
		MemoryPersonaTable const & table
	) -> std::string;

	// returns what is being told, such as "I argued with a tall stranger in red"
	[[nodiscard]]
	auto render_memory_report_text(MemoryReport const & report) -> std::string;

	// returns what is being said about someone or a place, such as "I like
	//   Wren Penn"
	[[nodiscard]]
	auto render_memory_opinion_text(
		MemoryReport const & report,
		CommunicationOpinion const & opinion
	) -> std::string;

	// returns a question, or the answer to one, such as "I was at the park"
	[[nodiscard]]
	auto render_memory_question_text(
		CommunicationContent const & content
	) -> std::string;

	// returns a feeling as a word, such as "likes"
	[[nodiscard]]
	auto render_memory_tie_text(
		MemoryTieKind const kind,
		i32 const strength
	) -> std::string_view;

	// returns why a tie changed, such as "argued, says Wren Penn"
	[[nodiscard]]
	auto render_memory_reason_text(
		MemoryTieReason const & reason,
		MemoryPersonaTable const & table
	) -> std::string;

	// returns what really happened, with everyone's real name
	[[nodiscard]]
	auto render_memory_event_text(
		entt::registry const & registry,
		MemoryEvent const event
	) -> std::string;
}

// -----------------------------------------------------------------------------
// -- memory truth
// -----------------------------------------------------------------------------

namespace csim
{
	// returns true if someone in the event is believed to be someone else
	// someone unknown or forgotten isn't a mistake
	[[nodiscard]]
	auto render_memory_claim_mistaken(
		entt::registry const & registry,
		MemoryClaim const & claim,
		MemoryPersonaTable const & table,
		entt::entity const believer,
		MemoryEventCreateInfo const & truth
	) -> bool;
}
