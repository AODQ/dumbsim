#include <sim/character-name.hpp>

#include <srat/core-array.hpp>

#include <string_view>
#include <vector>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

static constexpr srat::array<std::string_view, 64> skImplNameGiven {{
	"Ada", "Bram", "Cora", "Dell", "Edda", "Finn", "Greta", "Hale",
	"Ines", "Jory", "Kesh", "Lark", "Mira", "Ned", "Odo", "Pell",
	"Quin", "Rhea", "Sable", "Tam", "Una", "Vale", "Wren", "Yara",
	"Zed", "Arlo", "Bess", "Cass", "Dov", "Elin", "Fenn", "Gil",
	"Hob", "Ivy", "Joss", "Kit", "Lena", "Moss", "Nell", "Orin",
	"Piers", "Rook", "Sage", "Thea", "Ulric", "Vera", "Wil", "Yves",
	"Anselm", "Briar", "Clem", "Dara", "Esme", "Flint", "Gwen", "Hugo",
	"Isolde", "Jarl", "Kara", "Leif", "Maeve", "Nico", "Oona", "Perrin",
}};

static constexpr srat::array<std::string_view, 96> skImplNameFamily {{
	"Ashdown", "Barrow", "Coldwell", "Dunmore", "Elsworth", "Fairhold",
	"Greaves", "Holloway", "Ironside", "Kettle", "Larkin", "Marlowe",
	"Northcott", "Oakes", "Pickering", "Quarry", "Ravel", "Stroud",
	"Thorne", "Underhill", "Vantage", "Whitlock", "Yarrow", "Brindle",
	"Copper", "Dray", "Fletch", "Gant", "Hobb", "Mercer", "Penn", "Tull",
	"Alder", "Beck", "Crane", "Drummond", "Eastman", "Frost", "Goode",
	"Hart", "Ingram", "Joyce", "Kemp", "Lowell", "Moor", "Nash", "Osgood",
	"Pryor", "Quill", "Rowe", "Sharpe", "Tanner", "Usher", "Vane", "Ward",
	"York", "Abbott", "Birch", "Cobb", "Dale", "Ellery", "Farrow",
	"Grove", "Hale", "Ashby", "Bellamy", "Carver", "Dorsey", "Emmet", "Finch",
	"Garrick", "Hewitt", "Ives", "Jessop", "Kirk", "Lister", "Mabry",
	"Norwood", "Orchard", "Paige", "Quenby", "Ridley", "Sexton", "Tilley",
	"Upton", "Vickers", "Weaver", "Yates", "Arden", "Bright", "Cutler",
	"Dunn", "Ewing", "Fowler", "Gale", "Haywood",
}};

// -----------------------------------------------------------------------------
// -- character name
// -----------------------------------------------------------------------------

auto csim::character_name_sample(SampleStream & stream) -> CharacterName
{
	return CharacterName {
		.given = static_cast<u16>(
			stream.nextU32Range(0u, static_cast<u32>(skImplNameGiven.size()))
		),
		.family = static_cast<u16>(
			stream.nextU32Range(0u, static_cast<u32>(skImplNameFamily.size()))
		),
	};
}

auto csim::character_name_unique(
	CharacterName const name,
	srat::slice<CharacterName const> const taken
) -> CharacterName
{
	u32 const givenCount = static_cast<u32>(skImplNameGiven.size());
	u32 const familyCount = static_cast<u32>(skImplNameFamily.size());
	std::vector<bool> used(givenCount * familyCount, false);
	for (CharacterName const other : taken) {
		used[other.family * givenCount + other.given] = true;
	}
	for (u32 step = 0u; step < givenCount * familyCount; ++step) {
		// -- another given name, then another family once those run out
		u32 const given = (name.given + step) % givenCount;
		u32 const family = (name.family + step / givenCount) % familyCount;
		CharacterName const candidate {
			.given = static_cast<u16>(given),
			.family = static_cast<u16>(family),
		};
		if (!used[family * givenCount + given]) { return candidate; }
	}
	SRAT_ASSERT(false && "every name is taken");
	return name;
}

auto csim::character_name_text(CharacterName const name) -> std::string
{
	SRAT_ASSERT(name.given < skImplNameGiven.size());
	SRAT_ASSERT(name.family < skImplNameFamily.size());
	std::string text { skImplNameGiven[name.given] };
	text += ' ';
	text += skImplNameFamily[name.family];
	return text;
}
