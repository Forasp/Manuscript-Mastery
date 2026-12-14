# Dressing hand-off, round 2 (art)

Per room: each hero piece fitted so far (art/concepts/dressing/round2_fit.json), its real footprint and reserve
disc radius. Blender x0..x1 / y0..y1 from the origin (bottom centre of the footprint; --wall pieces: of the back
face, back at y = 0). Engine (kit_layout.to_engine): Blender (x, y, z) is (-x, z, y). Placement ("where") is Room
re-layout's; 'where' proposes the largest free disc of the 34165985 floor audit (open_discs, less round 1's
pick discs) that holds the piece's reserve radius, biggest pieces first, in engine-world x,z like round 1's picks.

| Room | Piece | Mesh | W x D x H m | footprint x0,x1,y0,y1 | wall | tris | tex | disc r | where (proposed) |
|---|---|---|---|---|---|---:|---:|---:|---|
| shared | Three hanging bundles of dried herbs tied with twine, lavender, sage and rosemary, one small clump each | SM_SmallHerbBundle | 0.49 x 0.16 x 0.59 | -0.25, 0.24, -0.16, 0.00 | yes | 1493 | 512 | 0.76 | surface clutter (kit-style, on tables and shelves) |
| shared | A set of four small glazed apothecary jars with cork stoppers and paper labels, standing in a row | SM_SmallApothecaryJars | 0.43 x 0.15 x 0.18 | -0.22, 0.21, -0.07, 0.07 |  | 1498 | 512 | 0.73 | surface clutter (kit-style, on tables and shelves) |
| shared | A single yellow oilskin sou'wester coat hanging from one iron peg | SM_SmallOilskinCoat | 0.75 x 0.38 x 1.09 | -0.37, 0.37, -0.38, -0.00 | yes | 1498 | 512 | 0.92 | surface clutter (kit-style, on tables and shelves) |
| shared | A pair of worn black rubber sea boots standing upright | SM_SmallSeaBoots | 0.35 x 0.35 x 0.42 | -0.18, 0.18, -0.18, 0.18 |  | 1500 | 512 | 0.75 | surface clutter (kit-style, on tables and shelves) |
| shared | A small set of stacked brass balance weights and a pile of coins on a flat tray | SM_SmallBrassWeights | 0.25 x 0.25 x 0.14 | -0.13, 0.13, -0.13, 0.13 |  | 1497 | 512 | 0.68 | surface clutter (kit-style, on tables and shelves) |
| shared | A row of five small clay pigment pots with ground colour and a stone muller | SM_SmallPigmentPots | 0.54 x 0.40 x 0.12 | -0.27, 0.27, -0.20, 0.20 |  | 1500 | 512 | 0.84 | surface clutter (kit-style, on tables and shelves) |
| shared | A coil of thick hemp rope beside one wooden lobster creel | SM_SmallRopeCreel | 0.76 x 1.04 x 0.49 | -0.38, 0.38, -0.52, 0.52 |  | 1993 | 1024 | 1.14 | surface clutter (kit-style, on tables and shelves) |
| shared | A set of five old hand tools: hammer, saw, chisel, mallet and pincers, laid side by side | SM_SmallHandTools | 0.53 x 0.12 x 0.35 | -0.27, 0.27, -0.06, 0.06 |  | 1500 | 512 | 0.77 | surface clutter (kit-style, on tables and shelves) |
| shared | A short festival garland of dried wheat, leaves and ribbons in a gentle swag | SM_SmallGarland | 0.76 x 0.22 x 0.50 | -0.38, 0.38, -0.22, -0.00 | yes | 1494 | 512 | 0.90 | surface clutter (kit-style, on tables and shelves) |
| vestibule | a great curved circulation desk with a brass book-return hopper | SM_VestibuleGreatCurvedCirculationDesk | 1.72 x 1.42 x 1.09 | -0.86, 0.86, -0.71, 0.71 |  | 5000 | 1024 | 1.61 | disc -6.77,4.88 |
| vestibule | a tall hooded porter's chair | SM_VestibuleTallHoodedPorterChair | 0.77 x 0.62 x 1.89 | -0.39, 0.39, -0.31, 0.31 |  | 2998 | 1024 | 0.99 | no free audit disc: your pick |
| vestibule | a standing brass clock on a carved pedestal | SM_VestibuleStandingBrassClock | 0.62 x 0.47 x 2.09 | -0.31, 0.31, -0.23, 0.23 |  | 2999 | 1024 | 0.89 | no free audit disc: your pick |
| vestibule | a coat-stand tree hung with small lanterns | SM_VestibuleCoatStandTreeHung | 0.74 x 0.78 x 1.90 | -0.37, 0.37, -0.39, 0.39 |  | 2500 | 512 | 1.04 | disc 4.73,5.12 |
| reading-room | a round reading pod of curved desks around a central lamp post | SM_ReadingRoomRoundReadingPod | 2.21 x 2.22 x 1.59 | -1.11, 1.10, -1.11, 1.11 |  | 4988 | 1024 | 2.07 | disc 260.48,4.12 |
| reading-room | a single wing armchair | SM_ReadingRoomWingArmchair | 0.96 x 1.07 x 1.20 | -0.48, 0.48, -0.53, 0.53 |  | 3000 | 1024 | 1.22 | no free audit disc: your pick |
| bindery | a wooden hand printing press | SM_BinderyWoodenHandPrintingPress | 1.61 x 1.75 x 1.90 | -0.81, 0.80, -0.88, 0.88 |  | 4000 | 1024 | 1.69 | disc 499.88,-4.62 |
| bindery | a heavy iron guillotine paper cutter | SM_BinderyHeavyIronGuillotinePaper | 1.19 x 1.47 x 1.30 | -0.59, 0.59, -0.73, 0.74 |  | 2999 | 1024 | 1.44 | disc 501.88,4.88 |
| long-stair | a stone philosopher's bust on a column | SM_LongStairStonePhilosopherBust | 0.75 x 0.67 x 1.90 | -0.38, 0.37, -0.33, 0.33 |  | 2999 | 1024 | 1.00 | disc 745.12,1.12 |
| long-stair | a landing bench with a lectern | SM_LongStairLandingBench | 1.33 x 1.39 x 1.30 | -0.67, 0.67, -0.69, 0.70 |  | 3000 | 1024 | 1.46 | disc 751.88,-4.62 |
| map-gallery | a large map table with a painted chart and brass weights | SM_MapGalleryLargeMapTable | 3.00 x 1.90 x 0.95 | -1.50, 1.50, -0.95, 0.95 |  | 3998 | 1024 | 2.28 | disc 982.12,-1.38 |
| map-gallery | a terrestrial globe on a stand | SM_MapGalleryTerrestrialGlobe | 1.05 x 1.06 x 1.30 | -0.53, 0.53, -0.53, 0.53 |  | 2994 | 1024 | 1.25 | no free audit disc: your pick |
| map-gallery | a ship model in a glass case | SM_MapGalleryShipModel | 1.99 x 1.04 x 1.41 | -0.99, 0.99, -0.52, 0.52 |  | 3702 | 1024 | 1.62 | disc 1002.88,-0.12 |
| chandlery | a candle-dipping wheel with tapers hanging from it | SM_ChandleryCandleDippingWheelWithTapers | 1.43 x 1.43 x 1.80 | -0.71, 0.72, -0.71, 0.71 |  | 3982 | 1024 | 1.51 | disc 1242.47,-4.62 |
| chandlery | big copper wax vats on a brick hearth | SM_ChandleryBigCopperWaxVats | 1.99 x 1.14 x 1.20 | -1.00, 0.99, -0.57, 0.57 |  | 3999 | 1024 | 1.65 | disc 1251.72,3.62 |
| chandlery | a cart with a tallow barrel | SM_ChandleryCartWithATallow | 1.84 x 1.33 x 1.20 | -0.92, 0.92, -0.67, 0.67 |  | 2999 | 1024 | 1.64 | disc 1252.72,-2.38 |
| scriptorium | a tall slanted copying desk with a stool | SM_ScriptoriumTallSlantedCopyingDesk | 0.94 x 1.18 x 1.50 | -0.47, 0.47, -0.59, 0.59 |  | 3000 | 1024 | 1.25 | disc 1496.47,3.62 |
| scriptorium | a lectern with a chained great book | SM_ScriptoriumLecternWithAChained | 1.22 x 0.80 x 1.50 | -0.61, 0.61, -0.40, 0.40 |  | 2990 | 1024 | 1.23 | no free audit disc: your pick |
| scriptorium | an ink-grinding table with pigment pots | SM_ScriptoriumInkGrindingTableWithPigment | 1.26 x 0.93 x 0.94 | -0.63, 0.63, -0.47, 0.46 |  | 2998 | 1024 | 1.28 | disc 1507.22,-5.62 |
| scriptorium | a revolving bookwheel reading machine | SM_ScriptoriumRevolvingBookwheelReadingMachine | 1.77 x 1.62 x 1.60 | -0.89, 0.88, -0.81, 0.81 |  | 4996 | 1024 | 1.70 | disc 1501.22,-5.62 |
| chronicle-stacks | a great chronicle lectern with a huge open book | SM_ChronicleStacksGreatChronicleLectern | 1.14 x 0.75 x 1.60 | -0.57, 0.57, -0.37, 0.37 |  | 3989 | 1024 | 1.18 | disc 1738.38,-7.12 |
| orrery | a star-chart easel | SM_OrreryStarChartEasel | 0.97 x 0.80 x 1.80 | -0.49, 0.48, -0.40, 0.40 |  | 2498 | 512 | 1.13 | disc 1998.88,-2.62 |
| orrery | a celestial globe on a tripod | SM_OrreryCelestialGlobe | 0.82 x 0.82 x 1.39 | -0.41, 0.41, -0.41, 0.41 |  | 3000 | 1024 | 1.08 | disc 2003.62,3.38 |
| orrery | a telescope on a stepped wooden platform | SM_OrreryTelescopeOnAStepped | 1.71 x 0.83 x 2.00 | -0.85, 0.85, -0.41, 0.41 |  | 3992 | 1024 | 1.45 | disc 2006.12,-0.88 |
| orrery | a large brass astrolabe on a stand | SM_OrreryLargeBrassAstrolabe | 0.78 x 0.73 x 1.69 | -0.39, 0.39, -0.37, 0.37 |  | 3999 | 1024 | 1.03 | no free audit disc: your pick |
| still-room | an apothecary counter with brass scales | SM_StillRoomApothecaryCounterWithBrass | 1.41 x 0.58 x 1.10 | -0.71, 0.71, -0.29, 0.29 |  | 3971 | 1024 | 1.26 | disc 2255.88,1.88 |
| still-room | a big stone mortar and pestle on a stump | SM_StillRoomBigStoneMortar | 1.00 x 1.00 x 0.90 | -0.50, 0.50, -0.50, 0.50 |  | 2000 | 512 | 1.21 | disc 2251.12,-4.88 |
| cipher-cabinet | a cipher machine with brass rotor wheels and a keyboard | SM_CipherCabinetCipherMachineWithBrass | 1.35 x 0.99 x 1.10 | -0.67, 0.67, -0.49, 0.50 |  | 4000 | 1024 | 1.34 | disc 2505.88,5.12 |
| cipher-cabinet | a wall unit of tiny locked drawers | SM_CipherCabinetWallUnitOfTiny | 1.93 x 0.80 x 1.80 | -0.96, 0.96, -0.80, -0.00 | yes | 3000 | 1024 | 1.54 | wall: against a free wall run |
| cipher-cabinet | a codebook lectern | SM_CipherCabinetCodebookLectern | 0.90 x 0.68 x 1.30 | -0.45, 0.45, -0.34, 0.34 |  | 2495 | 512 | 1.06 | disc 2505.12,-3.62 |
| cipher-cabinet | a cryptographer's desk strewn with paper strips | SM_CipherCabinetCryptographerDeskStrewn | 2.05 x 1.30 x 0.99 | -1.02, 1.02, -0.65, 0.65 |  | 3000 | 1024 | 1.71 | disc 2496.88,-1.38 |
| dream-gallery | an upside-down armchair floating in the air | SM_DreamGalleryUpsideDownArmchairFloating | 0.83 x 0.74 x 1.10 | -0.42, 0.42, -0.37, 0.37 |  | 3000 | 1024 | 1.06 | no free audit disc: your pick |
| dream-gallery | a short staircase that leads nowhere | SM_DreamGalleryShortStaircase | 1.38 x 2.29 x 1.60 | -0.69, 0.69, -1.14, 1.14 |  | 3000 | 1024 | 1.83 | no free audit disc: your pick |
| dream-gallery | a canopy bed floating with drapes | SM_DreamGalleryCanopyBedFloating | 2.24 x 2.25 x 2.40 | -1.12, 1.12, -1.12, 1.13 |  | 4998 | 1024 | 2.09 | disc 2752.62,-0.12 |
| dream-gallery | a lone door frame opening onto clouds | SM_DreamGalleryLoneDoorFrame | 1.77 x 0.82 x 2.40 | -0.88, 0.89, -0.41, 0.41 |  | 2500 | 1024 | 1.47 | no free audit disc: your pick |
| memory-theatre | a memory cabinet with many numbered doors | SM_MemoryTheatreMemoryCabinetWithMany | 2.35 x 0.84 x 2.00 | -1.18, 1.18, -0.84, -0.00 | yes | 4000 | 1024 | 1.75 | wall: against a free wall run |
| memory-theatre | a speaker's rostrum | SM_MemoryTheatreSpeakerRostrum | 0.86 x 0.76 x 1.30 | -0.43, 0.43, -0.38, 0.38 |  | 3000 | 1024 | 1.07 | disc 3002.62,0.38 |
| counting-house | a counting desk with an abacus, scales and coin stacks | SM_CountingHouseCountingDesk | 1.44 x 0.91 x 1.10 | -0.72, 0.72, -0.46, 0.45 |  | 3971 | 1024 | 1.35 | disc 3248.98,0.88 |
| counting-house | a clerk's high desk with a tall stool | SM_CountingHouseClerkHighDesk | 0.91 x 0.95 x 1.50 | -0.45, 0.46, -0.48, 0.47 |  | 2999 | 1024 | 1.16 | disc 3255.48,5.88 |
| counting-house | an iron-bound strongbox | SM_CountingHouseIronBoundStrongbox | 1.05 x 0.64 x 0.60 | -0.53, 0.53, -0.32, 0.32 |  | 2000 | 512 | 1.12 | no free audit disc: your pick |
| counting-house | a tall coin-sorting cabinet | SM_CountingHouseTallCoinSortingCabinet | 0.93 x 0.51 x 1.90 | -0.46, 0.46, -0.51, -0.00 | yes | 2999 | 1024 | 1.03 | wall: against a free wall run |
| hearth-hall | a huge carved stone hearth surround | SM_HearthHallHugeCarvedStoneHearth | 3.84 x 1.73 x 2.60 | -1.92, 1.92, -1.73, 0.01 | yes | 4997 | 1024 | 2.61 | wall: against a free wall run |
| hearth-hall | a high-backed wooden settle | SM_HearthHallHighBackedWoodenSettle | 1.77 x 1.01 x 1.70 | -0.89, 0.89, -0.51, 0.51 |  | 3000 | 1024 | 1.52 | disc 3508.98,3.62 |
| hearth-hall | a long festival sideboard | SM_HearthHallLongFestivalSideboard | 2.91 x 1.06 x 1.09 | -1.45, 1.45, -1.06, 0.00 | yes | 3999 | 1024 | 2.05 | wall: against a free wall run |
| hearth-hall | an iron spit with a hanging cauldron | SM_HearthHallIronSpit | 1.82 x 0.71 x 1.50 | -0.91, 0.91, -0.35, 0.36 |  | 2997 | 1024 | 1.48 | no free audit disc: your pick |
| lens-room | a treadle lens-grinding lathe | SM_LensRoomTreadleLensGrindingLathe | 1.07 x 0.93 x 1.40 | -0.54, 0.54, -0.46, 0.46 |  | 3999 | 1024 | 1.21 | disc 3750.73,-5.38 |
| lens-room | a camera obscura box on legs | SM_LensRoomCameraObscuraBox | 0.96 x 0.67 x 1.60 | -0.48, 0.48, -0.34, 0.34 |  | 3000 | 1024 | 1.08 | disc 3749.48,0.62 |
| lens-room | a brass microscope on a stand | SM_LensRoomBrassMicroscope | 0.28 x 0.26 x 0.60 | -0.14, 0.14, -0.13, 0.13 |  | 2500 | 512 | 0.69 | disc 3739.73,-2.12 |
| automaton-workshop | a half-built automaton figure on an assembly stand | SM_AutomatonWorkshopHalfBuiltAutomatonFigure | 1.00 x 0.86 x 1.80 | -0.50, 0.50, -0.43, 0.43 |  | 4961 | 1024 | 1.16 | no free audit disc: your pick |
| automaton-workshop | a giant clockwork gear wheel leaning on the floor | SM_AutomatonWorkshopGiantClockworkGearWheel | 1.60 x 0.53 x 1.60 | -0.80, 0.80, -0.26, 0.26 |  | 3000 | 1024 | 1.34 | disc 4005.88,0.38 |
| automaton-workshop | a chain hoist on a wooden frame | SM_AutomatonWorkshopChainHoist | 1.25 x 0.72 x 2.40 | -0.62, 0.62, -0.36, 0.36 |  | 3000 | 1024 | 1.22 | disc 3997.62,6.62 |
| chapel-of-rites | a carved eagle lectern | SM_ChapelOfRitesCarvedEagleLectern | 1.03 x 0.81 x 1.79 | -0.52, 0.52, -0.41, 0.40 |  | 4000 | 1024 | 1.16 | disc 4241.62,-5.53 |
| chapel-of-rites | a gilded reliquary shrine | SM_ChapelOfRitesGildedReliquaryShrine | 0.61 x 0.57 x 1.60 | -0.30, 0.30, -0.28, 0.28 |  | 3998 | 1024 | 0.92 | no free audit disc: your pick |
| chapel-of-rites | a wrought-iron candle hearse with many candles | SM_ChapelOfRitesWroughtIronCandleHearse | 0.84 x 0.79 x 1.77 | -0.42, 0.42, -0.40, 0.39 |  | 2976 | 1024 | 1.08 | disc 4237.38,-5.53 |
| chapel-of-rites | a stone font carved with an open book | SM_ChapelOfRitesStoneFontCarved | 0.75 x 0.77 x 1.10 | -0.38, 0.38, -0.39, 0.39 |  | 2997 | 1024 | 1.04 | no free audit disc: your pick |
| music-room | a pipe organ console with a rank of pipes | SM_MusicRoomPipeOrganConsole | 2.04 x 1.71 x 3.00 | -1.02, 1.02, -1.71, 0.00 | yes | 4996 | 1024 | 1.83 | wall: against a free wall run |
| music-room | a glass armonica on a table | SM_MusicRoomGlassArmonica | 1.47 x 0.60 x 1.00 | -0.74, 0.73, -0.30, 0.30 |  | 2993 | 1024 | 1.29 | disc 4495.12,1.38 |
| music-room | a carved music stand | SM_MusicRoomCarvedMusicStand | 0.87 x 0.83 x 1.30 | -0.43, 0.44, -0.42, 0.41 |  | 1997 | 512 | 1.10 | no free audit disc: your pick |
| music-room | a serpent horn and a viola d'amore on stands | SM_MusicRoomSerpentHorn | 1.25 x 0.61 x 1.50 | -0.62, 0.63, -0.30, 0.30 |  | 2978 | 1024 | 1.20 | disc 4494.38,5.88 |
| little-theatre | a prompter's box | SM_LittleTheatrePrompterBox | 0.78 x 0.66 x 1.00 | -0.39, 0.39, -0.33, 0.33 |  | 2500 | 512 | 1.01 | no free audit disc: your pick |
| little-theatre | a wicker property basket on wheels | SM_LittleTheatreWickerPropertyBasket | 0.82 x 0.79 x 0.81 | -0.41, 0.41, -0.39, 0.40 |  | 2500 | 512 | 1.07 | no free audit disc: your pick |
| little-theatre | a rolling bank of footlights | SM_LittleTheatreRollingBankOfFootlights | 1.73 x 0.52 x 0.50 | -0.87, 0.87, -0.26, 0.26 |  | 2500 | 512 | 1.41 | disc 4749.23,-7.38 |
| catalogue-hall | a card-catalogue island of tiny drawers with brass label frames | SM_CatalogueHallCardCatalogueIslandOfTiny | 1.43 x 1.10 x 1.30 | -0.72, 0.71, -0.55, 0.55 |  | 5000 | 1024 | 1.40 | disc 5016.12,-11.12 |
| catalogue-hall | a round central reading pod | SM_CatalogueHallRoundCentralReadingPod | 1.12 x 1.13 x 1.59 | -0.56, 0.56, -0.56, 0.56 |  | 4997 | 1024 | 1.29 | no free audit disc: your pick |
| keepers-quarters | a window-seat nook with cushions | SM_KeepersQuartersWindowSeatNookWithCushions | 3.01 x 1.25 x 2.20 | -1.51, 1.51, -1.26, -0.01 | yes | 3000 | 1024 | 2.13 | wall: against a free wall run |
| keepers-quarters | a small black kitchen range with a kettle | SM_KeepersQuartersSmallBlackKitchenRange | 0.95 x 0.76 x 1.30 | -0.47, 0.47, -0.76, -0.00 | yes | 3000 | 1024 | 1.11 | wall: against a free wall run |
| keepers-quarters | a chart table with a sea chart | SM_KeepersQuartersChartTable | 2.33 x 1.56 x 0.95 | -1.17, 1.17, -0.78, 0.78 |  | 2999 | 1024 | 1.90 | disc 5247.88,-4.62 |
| tablet-vault | a tall clay jar holding scroll rolls | SM_TabletVaultTallClayJar | 0.77 x 0.77 x 1.10 | -0.38, 0.38, -0.38, 0.39 |  | 2000 | 512 | 1.04 | disc 5756.12,-2.12 |
| tablet-vault | a carved stone lamp niche | SM_TabletVaultCarvedStoneLampNiche | 0.85 x 0.39 x 1.50 | -0.42, 0.42, -0.39, -0.00 | yes | 2500 | 1024 | 0.97 | wall: against a free wall run |
| ash-stack | a cracked cast-iron stove | SM_AshStackCrackedCastIronStove | 0.75 x 0.77 x 1.40 | -0.38, 0.38, -0.38, 0.39 |  | 2999 | 1024 | 1.04 | disc 5999.12,-7.62 |
| ash-stack | a charred reading chair | SM_AshStackCharredReadingChair | 1.00 x 0.96 x 1.20 | -0.50, 0.50, -0.48, 0.48 |  | 2999 | 1024 | 1.20 | disc 5992.62,-7.38 |
| ash-stack | a burned lectern | SM_AshStackBurnedLectern | 0.78 x 0.60 x 1.40 | -0.39, 0.39, -0.30, 0.30 |  | 2498 | 1024 | 0.99 | no free audit disc: your pick |
| lead-stack | a lead-lined cabinet | SM_LeadStackLeadLinedCabinet | 1.27 x 1.58 x 1.90 | -0.63, 0.64, -1.58, 0.00 | yes | 2499 | 1024 | 1.51 | wall: against a free wall run |
| lead-stack | a chain hoist with a pulley and hook | SM_LeadStackChainHoist | 0.59 x 1.70 x 2.41 | -0.29, 0.30, -0.85, 0.85 |  | 3000 | 1024 | 1.40 | disc 6251.12,-0.12 |
| lead-stack | a clerk's standing desk with a lead weight | SM_LeadStackClerkStandingDesk | 1.12 x 1.00 x 1.30 | -0.56, 0.56, -0.50, 0.50 |  | 2496 | 1024 | 1.25 | disc 6249.62,7.12 |
| loop-stack | a frost-locked lectern | SM_LoopStackFrostLockedLectern | 0.70 x 0.66 x 1.38 | -0.35, 0.35, -0.33, 0.33 |  | 2984 | 1024 | 0.98 | disc 6501.62,-6.88 |
| loop-stack | a frozen clock | SM_LoopStackFrozenClock | 0.67 x 0.62 x 2.09 | -0.34, 0.34, -0.31, 0.31 |  | 2992 | 1024 | 0.96 | disc 6493.12,-1.88 |
| loop-stack | an ice-covered reading desk | SM_LoopStackIceCoveredReadingDesk | 1.48 x 1.46 x 1.09 | -0.74, 0.74, -0.73, 0.73 |  | 2978 | 1024 | 1.54 | disc 6497.38,-6.62 |
| lodestone-stack | a black lodestone on a stone plinth | SM_LodestoneStackBlackLodestone | 0.56 x 0.56 x 1.20 | -0.28, 0.28, -0.28, 0.28 |  | 2499 | 1024 | 0.90 | disc 7004.88,7.88 |
| lodestone-stack | bent compass stands | SM_LodestoneStackBentCompassStands | 0.75 x 0.76 x 1.29 | -0.37, 0.37, -0.38, 0.38 |  | 2498 | 1024 | 1.03 | disc 7003.38,-7.62 |
| lodestone-stack | an iron needle sculpture | SM_LodestoneStackIronNeedleSculpture | 0.92 x 0.80 x 2.19 | -0.46, 0.46, -0.40, 0.40 |  | 2500 | 1024 | 1.11 | disc 6998.38,-0.12 |
| flett-shelves | a worn ship's figurehead | SM_FlettShelvesWornShipFigurehead | 1.03 x 0.73 x 1.80 | -0.52, 0.51, -0.73, -0.00 | yes | 3995 | 1024 | 1.13 | wall: against a free wall run |
| flett-shelves | a brass barometer on a stand | SM_FlettShelvesBrassBarometer | 0.67 x 0.59 x 1.60 | -0.33, 0.33, -0.29, 0.30 |  | 1999 | 512 | 0.94 | disc 7249.90,-4.97 |
| own-timeline-wing | a tall long-case clock | SM_OwnTimelineWingTallLongCaseClock | 0.62 x 0.52 x 2.19 | -0.31, 0.31, -0.26, 0.26 |  | 2999 | 1024 | 0.91 | no free audit disc: your pick |
| own-timeline-wing | a glass case of mementos | SM_OwnTimelineWingGlassCaseOfMementos | 0.57 x 0.52 x 1.50 | -0.28, 0.28, -0.26, 0.26 |  | 2996 | 1024 | 0.88 | no free audit disc: your pick |
| own-timeline-wing | a carved family-tree screen | SM_OwnTimelineWingCarvedFamilyTreeScreen | 1.25 x 0.27 x 1.99 | -0.63, 0.63, -0.14, 0.13 |  | 2999 | 1024 | 1.14 | disc 7523.12,-0.88 |
| returns | a returns desk counter with a brass bell | SM_ReturnsReturnsDeskCounter | 1.91 x 1.30 x 1.10 | -0.95, 0.95, -0.65, 0.65 |  | 4000 | 1024 | 1.66 | disc 6749.88,-4.12 |
| returns | a wooden book trolley | SM_ReturnsWoodenBookTrolley | 1.20 x 0.73 x 1.00 | -0.60, 0.60, -0.36, 0.36 |  | 2500 | 1024 | 1.20 | disc 6750.12,-0.38 |
| returns | a sorting rack of pigeonholes | SM_ReturnsSortingRackOfPigeonholes | 3.41 x 1.15 x 1.80 | -1.70, 1.70, -1.15, -0.00 | yes | 3000 | 1024 | 2.30 | wall: against a free wall run |
| keepers-bedroom | a four-poster bed | SM_KeepersBedroomFourPosterBed | 1.92 x 1.77 x 2.30 | -0.96, 0.96, -0.88, 0.88 |  | 4996 | 1024 | 1.80 | disc 7746.88,-1.12 |

## Added per room (one of each round-2 piece, plus one variant of each round-1 pick)

| Room | Round-2 meshes (draw calls) | Round-2 tris | Round-2 MiB | Round-1 MiB | Total MiB (information; no per-room cap) |
|---|---:|---:|---:|---:|---:|
| ash-stack | 3 | 8496 | 48.0 | 0.0 | 48.0 |
| automaton-workshop | 3 | 10961 | 48.0 | 16.0 | 64.0 |
| bindery | 2 | 6999 | 32.0 | 0.0 | 32.0 |
| catalogue-hall | 2 | 9997 | 32.0 | 16.0 | 48.0 |
| chandlery | 3 | 10980 | 48.0 | 0.0 | 48.0 |
| chapel-of-rites | 4 | 13971 | 64.0 | 16.0 | 80.0 |
| chronicle-stacks | 1 | 3989 | 16.0 | 16.0 | 32.0 |
| cipher-cabinet | 4 | 12495 | 52.0 | 0.0 | 52.0 |
| counting-house | 4 | 11969 | 52.0 | 0.0 | 52.0 |
| dream-gallery | 4 | 13498 | 64.0 | 16.0 | 80.0 |
| flett-shelves | 2 | 5994 | 20.0 | 0.0 | 20.0 |
| hearth-hall | 4 | 14993 | 64.0 | 0.0 | 64.0 |
| keepers-bedroom | 1 | 4996 | 16.0 | 0.0 | 16.0 |
| keepers-quarters | 3 | 8999 | 48.0 | 0.0 | 48.0 |
| lead-stack | 3 | 7995 | 48.0 | 0.0 | 48.0 |
| lens-room | 3 | 9499 | 36.0 | 16.0 | 52.0 |
| little-theatre | 3 | 7500 | 12.0 | 16.0 | 28.0 |
| lodestone-stack | 3 | 7497 | 48.0 | 0.0 | 48.0 |
| long-stair | 2 | 5999 | 32.0 | 0.0 | 32.0 |
| loop-stack | 3 | 8954 | 48.0 | 0.0 | 48.0 |
| map-gallery | 3 | 10694 | 48.0 | 16.0 | 64.0 |
| memory-theatre | 2 | 7000 | 32.0 | 16.0 | 48.0 |
| music-room | 4 | 12964 | 52.0 | 16.0 | 68.0 |
| orrery | 4 | 13489 | 52.0 | 32.0 | 84.0 |
| own-timeline-wing | 3 | 8994 | 48.0 | 16.0 | 64.0 |
| reading-room | 2 | 7988 | 32.0 | 0.0 | 32.0 |
| returns | 3 | 9500 | 48.0 | 0.0 | 48.0 |
| scriptorium | 4 | 13984 | 64.0 | 0.0 | 64.0 |
| shared | 9 | 13973 | 48.0 | 0.0 | 48.0 |
| still-room | 2 | 5971 | 20.0 | 0.0 | 20.0 |
| tablet-vault | 2 | 4500 | 20.0 | 0.0 | 20.0 |
| vestibule | 4 | 13497 | 52.0 | 16.0 | 68.0 |
