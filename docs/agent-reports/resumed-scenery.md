# Recovered scenery and interior references

This note records the references checked during recovery and the design decisions visible in the recovered source.

## Square and courtyard

- Christina E. Crawford's study of Moscow's Novye Cheremushki describes freestanding apartment blocks, diagonal views and movement through shared outdoor spaces. Owen Hatherley's account also records benches and fountains set among the apartment blocks. [Crawford, *The Case for Saving Socialist Space*, p. 266](https://static1.squarespace.com/static/55f1c0eae4b052f336aef9a8/t/60942cca52893f18759b6a60/1620323530502/CRAWFORD_Case%2Bto%2BSave%2BSocialist%2BSpace_Research%2BCompanion%2Bto%2BLandscape_2019.pdf#page=9) · [Hatherley, *Radical Suburbs*](https://www.new-east-archive.org/features/show/4235/soviet-mass-housing-novye-cheryomushki-belyayevo-suburbs)
- Stalwart's fictional plan links entrances, playground and garages with a paved spine, an eastern approach and worn shortcuts. `PlanSquare` produces the layout during site planning. `BuildSquare` uses it to place paving, beds, benches and steps. Courtyard objects use the site and its paths for placement.

## Facade and rooms

- The Museum of Estonian Architecture's Mustamäe record documents repeated panel housing in a planned Tallinn microdistrict. Ioana Chinan's Romanian fieldwork is a regional comparison for resident-enclosed loggias. The Zimmerli exhibition documents standardized Soviet paint, wallpaper, tile and furniture options alongside everyday household objects. [Museum of Estonian Architecture, Mustamäe II](https://arhitektuurimuuseum.ee/eng/collection-diary/five-storey-apartment-building-in-mustamae-tallinn/) · [Chinan, UC Berkeley, PDF p. 109](https://escholarship.org/content/qt7mz1s8xs/qt7mz1s8xs.pdf?t=qqtw00#page=109) · [Zimmerli Art Museum, *Everyday Soviet*](https://zimmerli.rutgers.edu/node/331)
- The recovered facade uses the block's window and loggia slots to place assorted enclosures, dishes, AC units, cables and laundry. The placement and materials are scene choices. The glass shader uses seeded furnishings and room layouts. The facade builder can emit optional cloth attachment and rest data, while the scene build currently requests the mesh alone.

## Statue and objects

- The State Russian Museum shows monumental figures in its survey of Soviet art. The Russian Design Museum's VAZ-2101 provides a reference for the proportions of a period compact sedan. [State Russian Museum, centenary exhibition](https://rusmuseumvrm.ru/online_resources/art_gallery/100_let_ussr/index.php?lang=en&p=0&page=3&ps=20&show=alpha&t=828) · [Russian Design Museum, VAZ-2101](https://russiandesignmuseum.ru/objects/avtomobil-vaz-2101-zhiguli/)
- Stalwart's worker carries a sledgehammer on his shoulder and stands on a tiered plinth with a blank plaque and a wreath. The design and its placement facing the building are original to the scene. The generator places generic cars, a rug frame, laundry poles, a kiosk and other everyday objects around the courtyard.
