# City generation

## Long-term purpose

Towns are built by a generator instead of by hand: large maps whose
neighbourhoods feel like they belong where they are. A dense core of
towers gives way to apartment blocks, then to shops and strip malls along
the main roads, then to houses with fenced front yards, then to
countryside with farms and a few villages along the roads out of town.

The generator must eventually support:

- any population and map size, from a village to a metropolis
- every place the sim needs (homes, offices, stores, venues, churches,
  fields, depots, transit), placed where it makes sense
- building kinds the sim does not use yet (hotels, malls, parking lots,
  warehouses, farms), so new systems find places ready for them
- addresses (street names and house numbers) that characters learn and
  talk about
- visibility and trespass that matter to crime: fences, hedges, lawns,
  alleys, back doors
- deterministic results from the world seed, identical across compilers

## Shape

Generation is a pipeline of separate, inspectable stages. Every stage is
pure data in `src/city` (library `crime-sim-city`, integer math only), and
only the last one touches the sim.

1. **Fields** (`city-field`): density and wealth on a coarse grid. Density
   has one hot core, a few small peaks out in the country (villages), and
   low-frequency noise. Wealth is noise with a bias towards one side of
   town. Density picks the zone of a place: Core, Urban, Commercial,
   Residential, Rural.
2. **Roads** (`city-road`): axis-aligned. Two avenues cross at the core
   and run to the edges of the map. The land between them is split
   recursively (a BSP), each split laying a street along the split line,
   until blocks are the size their zone wants. A street is only laid where
   the land beside it is developed. Every laid street is then joined to its
   parent street, so the network is connected all the way to the avenues.
   Streets that stop where development ends become cul-de-sacs.
3. **Blocks and lots** (`city-lot`): each BSP leaf is a block. Lots are
   cut along the sides that face a street, so each lot has a front. The
   zone decides the cut: shallow house lots back to back (front yard, no
   back yard), wide commercial lots, whole perimeter blocks for apartments
   around a courtyard, tower lots in the core, wide farms in the country.
4. **Program and placement** (`city-program`): from the population, work
   out how many of each place the town needs (churches of every faith,
   taverns, cafes, stores, offices, fields, parks, depots...). Then assign
   each one to the best-scoring lot: right zone, frontage, corners, spread
   away from others of its kind. Lots left over get the zone's default
   (houses, apartments, towers, offices, parking, farms).
5. **Templates** (`city-template`): one small program per building kind,
   `(lot, front side, density, wealth, rng) -> CityBuildingPlan`. A
   template draws in the lot's own frame (street at the top), and the plan
   is turned into world space afterwards. A plan holds tile paints, floors
   above and below, stairs, sites with their areas and roles, and what
   each site is for (home and how many live there, venue, workplace,
   store, church, field). Plans are validated before stamping.
6. **Addresses**: every street is named, and every lot facing it gets a
   number, odd on one side and even on the other.
7. **Transit and depots**: suspended rails run above the avenues, with
   stations closer together where density is high. An underground line
   runs below the core. Parcel depots go on commercial lots near the
   avenues, spread out across the homes they serve.
8. **Stamp** (`src/scenario/scenario-city.cpp`): writes the plans into
   zones, regions, sites, venues, churches, households and transit lines,
   then reuses the town scenarios' staffing, faiths, teams and lore.

The generated town is the new `ScenarioKind::City` (and `Metropolis`). The
hand-built scenarios stay as test fixtures.

## This step

All of it, in order: fields, roads, lots, program, the existing buildings
as templates, the City scenario, new templates, addresses, fences and
lawns, transit placement, the city lab panel in the app, and path
performance once the bigger map is measured.

## Deliberately left out

- Curved or diagonal roads: rotated roads look bad on a square tile grid.
  The road stage owns the street geometry, so a later version can add them
  without touching lots or templates.
- Hotel guests, mall shoppers and parking: the places exist, staffed as
  workplaces, but no system uses their rooms or stalls yet. Each template
  marks its areas with roles so later systems find them.
- Rebuilding a single lot in a live world: plans are made at world
  creation only.

## Known risks

- Population per area is far below a real city, so the map is compressed:
  fewer blocks than real life, still at real building sizes.
- Path search cost grows with map size. The A* is weighted and heads
  straight for the goal, so it may hold up; it gets measured on the big
  map before anything hierarchical is built.
- Systems that assumed the old grid (tram layouts, crosswalk shapes) are
  reused as they are, so streets keep the old cross-section (sidewalk 2,
  road 4) and avenues only add wider sidewalks.
