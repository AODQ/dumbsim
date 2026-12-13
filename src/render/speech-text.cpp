#include <render/speech-text.hpp>

#include <core/core-enum.hpp>

auto csim::render_speech_text(CommunicationKind const kind) -> std::string_view
{
	switch (kind) {
		case CommunicationKind::Greet: return "hi";
		case CommunicationKind::SmallTalk: return "...";
		case CommunicationKind::Gossip: return "did you hear?";
		case CommunicationKind::Opinion: return "if you ask me...";
		case CommunicationKind::Apologize: return "i'm sorry";
		case CommunicationKind::Announcement: return "dinner!";
		case CommunicationKind::Rebuff: return "not now";
		case CommunicationKind::Farewell: return "bye";
		case CommunicationKind::Argue: return "!!";
		case CommunicationKind::Question: return "say...?";
		case CommunicationKind::Answer: return "well...";
		case CommunicationKind::Recruit: return "join us";
		case CommunicationKind::Shout: return "THIEF!";
		case CommunicationKind::Confront: return "stop looking at me!";
		case CommunicationKind::Gathering: return "we're meeting...";
		case CommunicationKind::Account: return "the other day...";
		case CommunicationKind::MakeWay: return "excuse me";
		case CommunicationKind::Invitation: return "want to meet up?";
		case CommunicationKind::Accept: return "sure";
		case CommunicationKind::Decline: return "can't make it";
		case CommunicationKind::Flirt: return "you look great today";
		case CommunicationKind::FlirtBack: return "not so bad yourself";
		case CommunicationKind::Spurn: return "i'm not interested";
		case CommunicationKind::Propose: return "what are we?";
		case CommunicationKind::ProposalYes: return "yes!";
		case CommunicationKind::ProposalNo: return "i don't think so";
		case CommunicationKind::BreakUp: return "it's over";
		case CommunicationKind::RomanceGossip: return "guess who's seeing who";
		case CommunicationKind::Accuse: return "are you seeing someone?";
		case CommunicationKind::Deny: return "what? no!";
		case CommunicationKind::Admit: return "yes, and i'm leaving you";
		case CommunicationKind::Confess: return "yes... i'm so sorry";
		case CommunicationKind::PoliceReport: return "i need to report a crime";
		case CommunicationKind::Radio: return "copy that";
		case CommunicationKind::RecordsRequest:
			return "i need something from the records";
		case CommunicationKind::RecordsAnswer: return "here's what we have";
		case CommunicationKind::Police: return "police";
		// -- no line yet
		case CommunicationKind::Request:
		case CommunicationKind::Offer:
		case CommunicationKind::Order:
		case CommunicationKind::Response:
		case CommunicationKind::TransitLap:
		case CommunicationKind::Hours:
			return enum_name(kind);
	}
	return enum_name(kind);
}
