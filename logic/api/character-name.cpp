#include <api/character-name.hpp>

#include <srat/core-array.hpp>

#include <string_view>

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

auto csim::character_name_given_count() -> u32
{
	return static_cast<u32>(skImplNameGiven.size());
}

auto csim::character_name_family_count() -> u32
{
	return static_cast<u32>(skImplNameFamily.size());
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
