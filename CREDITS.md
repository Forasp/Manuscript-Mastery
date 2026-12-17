# Credits and provenance

---

## Generated assets

Made with generative tools on plans that grant the creator commercial ownership of the output. Each was reviewed, selected and usually further processed (fitted, retopologised, re-textured, cut, mixed) by the project.

| What | Tool | Where in the repo | How many |
|---|---|---|---|
| 3D models: themed bookcases, furniture, room dressing, small props, the keeper and simulacra sources | **Tripo** (Tripo Studio) | `project/assets/models/` (the fitted game models), the `KIT_MM_SM_*` textures, `art/trials/tripo_keeper/` | about 250 generations: the bookcase rounds, dressing rounds 1–2, small props, locus objects |
| Book-cover paintings, look-dev images, some textures and prop art | **OpenAI image model** (gpt-image), run through ElevenLabs | `art/textures/cover_art/`, `project/assets/cover_*`, `art/textures/source/T_*_gpt.png` | 289 generations (276 covers) |
| Concept images (locus images, reading-view concepts) | **Google AI** image generation | `art/concepts/` | 16 tagged files (IPTC "Made with Google AI") |
| Voice, sound effects, ambience and music | **ElevenLabs** | `audio/src/` (MP3 sources, with C2PA content credentials) → `project/assets/audio/` (OGG) | 742 source takes, 717 game files |
| The narration | **ElevenLabs** (a voice made for this game from a written description) | `project/assets/audio/vo_flett_*.ogg` | 258 lines |

**Not used:** no model from the Tripo community gallery (its paid-plan uploads are licensed for non-commercial use only). No marketplace or asset-store packs.

**Made by the project without generation:**
- the building kit and architecture (`KIT_MM_*` pieces that are not Tripo fits: walls, floors, the standard bookcases, book blanks, documents, the bedroom), built procedurally by the Blender scripts in `art/blender/scripts/`;
- procedural textures (`*_proc.png`, the bedroom textures from `art/tools/bedroom_textures.py`);
- the first-person hands and their rig;
- all writing (books, marginalia, lore), except the public-domain extracts below. The project's own new translations of public-domain sources count as project writing.

## Where the `KIT_MM_*` pieces come from

`KIT_MM_` is the prefix the engine's model importer (`tools/import_kit.py`) gives to the textures of the art kit when it is imported. There are 1,124 files in `project/assets/` (725 png, 399 jpg) covering **111 meshes** and 90 shared materials and documents.
- **85 meshes** are fits of Tripo generations: their ids are in the Tripo ledger (`bc-*` bookcases, `dr1-*`/`dr2-*` dressing, `sp-*` small props).
- A further **19** carry a ledger id through the fit tables (`art/concepts/dressing/round2_fit.json`), for example `dr2-cipher-cabinet-cryptographer…` → `SM_CipherCabinetCryptographerDeskStrewn`, and `dr1-candelabrum-1/2` → `SM_FloorCandelabra_1/2`.
- **7** are built by the project's Blender scripts (books, hearth, bedroom pieces).
- The shared materials come from `art/textures/materials.json` (sources `T_*_gpt.png`, gpt-image, or `*_proc.png`, procedural), or are rendered documents (`KIT_MM_doc_*`, the project's text in OFL fonts).
- **None comes from a marketplace pack.** No reference to any asset store, marketplace or third-party kit appears anywhere in either tree.

## Public-domain texts

Every work below is in the public domain worldwide on a strict test: the author, the translator and any editor of the edition used died in 1925 or earlier, and the work was first published in 1930 or earlier. No scripture of a living faith is used. Extracts are verbatim from the edition named, cut at sentence boundaries. Where the translation column says "new translation for this project", the English text is the project's own, made from the named source edition.

### The own-timeline wing

| Work | Author (dates) | Translation or edition used | Source |
|---|---|---|---|
| *The Odyssey* | Homer (fl. c. 8th c. BCE) | Samuel Butler (1835–1902), *The Odyssey, Rendered into English Prose*, 1900 | https://archive.org/details/odysseyrenderedi00homerich |
| *Fragments* | Sappho (7th–6th c. BCE) | H. T. Wharton (1846–1895), *Sappho: Memoir, Text, Selected Renderings and a Literal Translation*, 5th ed., London: John Lane, 1908 (reprinting the 3rd ed., 1895) | https://gutenberg.pglaf.org/5/7/3/9/57390/57390-0.txt |
| *Histories* | Herodotus (d. c. 425 BCE) | G. C. Macaulay (1851–1915), *The History of Herodotus*, vol. I, London: Macmillan, 1890 | https://archive.org/details/historyofherodo01hero |
| *Phaedrus* | Plato (d. 348/347 BCE) | Benjamin Jowett (1817–1893), *The Dialogues of Plato*, 3rd ed., vol. I, Oxford: Clarendon Press, 1892 | https://archive.org/details/dialoguesofplat01plat |
| *Poetics* | Aristotle (384–322 BCE) | S. H. Butcher (1850–1910), *Aristotle's Theory of Poetry and Fine Art*, 2nd ed., London: Macmillan, 1898 | https://archive.org/details/aristotlestheory00butc |
| *Elements*, Book I | Euclid (fl. c. 300 BCE) | Oliver Byrne (d. 1880), *The First Six Books of the Elements of Euclid*, London: William Pickering, 1847 | https://archive.org/details/firstsixbooksel00byrn |
| *De rerum natura* | Lucretius (c. 99–c. 55 BCE) | H. A. J. Munro (1819–1885), *T. Lucreti Cari De rerum natura libri sex*, 2nd ed., vol. II: Translation, Cambridge: Deighton, Bell, 1866 | https://archive.org/details/tlucreticaridere02lucr |
| *Aeneid* | Virgil (70–19 BCE) | John Dryden (1631–1700), *The Works of Virgil … Translated into English Verse*, London: Jacob Tonson, 1697 | https://archive.org/details/drydenworksofvirgil |
| *Metamorphoses* | Ovid (43 BCE–17/18 CE) | Arthur Golding (c. 1536–1606), *The .xv. Bookes of P. Ouidius Naso, entytuled Metamorphosis*, London: Willyam Seres, 1567 (EEBO-TCP transcription, CC0, checked against the 1567 scan) | https://github.com/textcreationpartnership/A08649 |
| *Meditations* | Marcus Aurelius (d. 180) | George Long (1800–1879), *The Thoughts of the Emperor M. Aurelius Antoninus*, Boston: Ticknor and Fields, 1864 (reprinting his 1862 translation) | https://archive.org/details/thoughtsemperor03longgoog |
| *Analects* | Confucius (d. 479 BCE) | James Legge (d. 1897), *The Chinese Classics*, vol. I: *Confucian Analects*, Hong Kong and London: Trübner, 1861 | https://archive.org/details/chineseclassics01legg_0 |
| *Epic of Gilgamesh*, the flood tablet | anonymous (Babylonian, c. 1200 BCE) | George Smith (1840–1876), *The Chaldean Account of Genesis*, 1st ed., London: Sampson Low, Marston, Searle, and Rivington, 1876 | https://archive.org/details/thechaldeanaccou00smituoft |
| *Shakuntala* | Kālidāsa (c. 5th c. CE) | Monier Monier-Williams (1819–1899), *Śakoontalá, or The Lost Ring*, 8th revised ed., London: Routledge, 1898 | https://gutenberg.pglaf.org/1/2/1/6/12169/12169-0.txt |
| *The Tale of Genji* (opening) | Murasaki Shikibu (d. c. 1014) | Suematsu Kenchō (1855–1920), *Genji Monogatari*, London: Trübner, 1882; text from the reprint in *Japanese Literature*, ed. Epiphanius Wilson (d. 1916), New York: Colonial Press, 1900 | https://gutenberg.pglaf.org/1/9/2/6/19264/19264-8.txt |
| *Rubáiyát* | Omar Khayyām (d. 1131) | Edward FitzGerald (d. 1883), *Rubáiyát of Omar Khayyám*, 1st ed., London: Bernard Quaritch, 1859 | https://archive.org/details/ru00biytofomaromarrich |
| *The Thousand and One Nights* (frame tale) | anonymous (medieval) | E. W. Lane (1801–1876), ed. Edward Stanley Poole (d. 1867), London: John Murray, 1859, in the Chatto & Windus reprint of 1912 | https://gutenberg.pglaf.org/3/4/2/0/34206/34206-0.txt |
| *Inferno* | Dante Alighieri (d. 1321) | H. W. Longfellow (d. 1882), *The Divine Comedy*, vol. I, Boston: Ticknor and Fields, 1867 | https://archive.org/details/divinecomedyofda671dant |
| *The Decameron* | Giovanni Boccaccio (d. 1375) | John Payne (1842–1916), *The Decameron of Giovanni Boccacci*, vol. I, London: Villon Society, 1886 | https://archive.org/details/decameronofgiova01bocc_0 |
| *The Canterbury Tales* (General Prologue) | Geoffrey Chaucer (d. 1400) | Middle English text, ed. W. W. Skeat (1835–1912), *The Complete Works of Geoffrey Chaucer*, vol. IV, 2nd ed., Oxford: Clarendon Press, 1900 | https://www.gutenberg.org/ebooks/22120 |
| *The Book of the City of Ladies* | Christine de Pizan (d. c. 1430) | Brian Anslay (d. 1536), *The Boke of the Cyte of Ladyes*, London: Henry Pepwell, 1521 (EEBO-TCP transcription, CC0) | https://github.com/textcreationpartnership/A20897 |
| *Essays* ("Of Bookes") | Michel de Montaigne (d. 1592) | John Florio (d. 1625), *Essays written in French by Michael Lord of Montaigne*, 2nd ed., London, 1613 (EEBO-TCP transcription, CC0) | https://github.com/textcreationpartnership/A68475 |
| *Don Quixote* (the library scene) | Miguel de Cervantes (d. 1616) | John Ormsby (d. 1895), *The Ingenious Gentleman Don Quixote of La Mancha*, London: Smith, Elder, 1885 | https://www.gutenberg.org/ebooks/996 |
| *The Tempest* | William Shakespeare (d. 1616) | First Folio, *Mr. William Shakespeares Comedies, Histories, & Tragedies*, London: Iaggard and Blount, 1623 (Wikisource transcription of copy West 192) | https://en.wikisource.org/wiki/Mr._William_Shakespeares_Comedies,_Histories,_%26_Tragedies_(West_192)/The_Tempest |
| *Areopagitica* | John Milton (d. 1674) | First edition, London, 1644 (Wikisource transcription of the 1644 scan) | https://en.wikisource.org/wiki/Areopagitica_(1644) |
| *Principia* (scholium) | Isaac Newton (d. 1727) | Andrew Motte (d. 1734), *The Mathematical Principles of Natural Philosophy*, vol. I, London: Benjamin Motte, 1729 | https://archive.org/details/bub_gb_Tm0FAAAAQAAJ |
| *Sidereus Nuncius* | Galileo Galilei (d. 1642) | New translation for this project from the first edition, Venice: Thomas Baglioni, 1610 | https://archive.org/details/ita-bnc-pos-0000056-001 |
| *Response to Sor Filotea* | Sor Juana Inés de la Cruz (d. 1695) | New translation for this project from *Fama, y obras posthumas*, ed. Juan Ignacio de Castorena y Ursúa (d. 1733), Madrid: Manuel Ruiz de Murga, 1700 | https://archive.org/details/famayobrasposthu00juan |
| *Dream of the Red Chamber* | Cao Xueqin (d. 1763) | H. Bencraft Joly (d. 1898), *Hung Lou Meng, Book I*, Hong Kong: Kelly & Walsh, 1892 | https://gutenberg.pglaf.org/9/6/0/9603/9603-8.txt |
| *Journey to the West* | Wu Cheng'en (d. c. 1582, attributed) | Timothy Richard (1845–1919), *A Mission to Heaven*, Shanghai: Christian Literature Society, 1913 | https://archive.org/details/cu31924074502034 |
| *The Interesting Narrative* | Olaudah Equiano (d. 1797) | Original English text, 1st ed., London, 1789 | https://gutenberg.pglaf.org/1/5/3/9/15399/15399-0.txt |
| *A Vindication of the Rights of Woman* | Mary Wollstonecraft (d. 1797) | Original English text, 1st American ed., Boston: Peter Edes for Thomas and Andrews, 1792 | https://en.wikisource.org/wiki/Index:Vindication_Women%27s_Rights_(Wollstonecraft).djvu |
| *Persuasion* | Jane Austen (d. 1817) | Original English text, *Northanger Abbey: and Persuasion*, London: John Murray, 1818 | https://en.wikisource.org/wiki/Index:Austen_-_Northanger_Abbey._Persuasion,_vol._IV,_1818.djvu |
| *Frankenstein* | Mary Shelley (1797–1851) | Original English text, 1st ed. (1818), London: Lackington, Hughes, Harding, Mavor & Jones | https://gutenberg.pglaf.org/4/1/4/4/41445/41445-0.txt |
| Notes on the Analytical Engine | Ada Lovelace (d. 1852) | Original English text, in *Scientific Memoirs*, vol. III, London: Richard and John E. Taylor, 1843, Note A | https://en.wikisource.org/wiki/Scientific_Memoirs/3/Sketch_of_the_Analytical_Engine_invented_by_Charles_Babbage,_Esq./Notes_by_the_Translator |
| *Narrative of the Life of Frederick Douglass* | Frederick Douglass (1818–1895) | Original English text, 1st ed., Boston: Anti-Slavery Office, 1845 | https://gutenberg.pglaf.org/2/23/23-0.txt |
| "The Raven" | Edgar Allan Poe (d. 1849) | Original English text, first printing, *The American Review*, New York, February 1845 | https://en.wikisource.org/wiki/Page:The_American_review_-_a_Whig_journal_of_politics,_literature,_art,_and_science_(1845).djvu/157 |
| *Jane Eyre* | Charlotte Brontë (d. 1855) | Original English text, London: Service & Paton, 1897 (text only; the edition's illustrations are not used) | https://gutenberg.pglaf.org/1/2/6/1260/1260-0.txt |
| *Moby-Dick* (opening) | Herman Melville (1819–1891) | Original English text, 1st American ed., New York: Harper & Brothers, 1851 | https://en.wikisource.org/wiki/Index:Moby-Dick_(1851)_US_edition.djvu |
| *On the Origin of Species* | Charles Darwin (d. 1882) | Original English text, 1st ed., London: John Murray, 1859 | https://gutenberg.pglaf.org/1/2/2/1228/1228-0.txt |
| *Great Expectations* | Charles Dickens (1812–1870) | Original English text, the 1867 Charles Dickens Edition (first published 1861) | https://gutenberg.pglaf.org/1/4/0/1400/1400-0.txt |
| *Alice's Adventures in Wonderland* | Lewis Carroll (Charles Dodgson, 1832–1898) | Original English text, London: Heinemann, 1907 (text only; the edition's illustrations and proem are not used) | https://gutenberg.pglaf.org/2/8/8/8/28885/28885-8.txt |
| *Middlemarch* (Finale) | George Eliot (1819–1880) | Original English text, New York and Boston: H. M. Caldwell, c. 1900 (Eliot's 1874 revised text) | https://gutenberg.pglaf.org/1/4/145/145-0.txt |
| *Kinder- und Hausmärchen* | Jacob Grimm (d. 1863) and Wilhelm Grimm (1786–1859) | Margaret Hunt (1831–1912), *Grimm's Household Tales*, vol. II, London: George Bell, 1884 | https://archive.org/details/grimmshouseholdt2grim |
| Fairy tales | Hans Christian Andersen (1805–1875) | Susanna Mary Paull (1812–1888), *Hans Andersen's Fairy Tales*, London and New York: Frederick Warne, 1888 | https://en.wikisource.org/wiki/Hans_Andersen%27s_Fairy_Tales/The_Dumb_Book |
| *Kalevala* | Elias Lönnrot, compiler (1802–1884) | W. F. Kirby (1844–1912), *Kalevala: The Land of Heroes*, Everyman's Library, London: J. M. Dent, 1907 | https://archive.org/details/kalevalalandofhe01kirbiala |
| *Leaves of Grass* | Walt Whitman (1819–1892) | Original English text, the "deathbed" edition, Philadelphia: David McKay, 1891–92 | https://archive.org/details/leavesofgrassinc00whitrich |
| *Door duisternis tot licht* (letters) | R. A. Kartini (1879–1904) | New translation for this project from the Dutch edition of J. H. Abendanon (1852–1925), 3rd printing, 's-Gravenhage: Luctor et Emergo, 1912 (first edition 1911) | https://gutenberg.pglaf.org/3/5/2/2/35220/35220-0.txt |
| *Dom Casmurro* | Machado de Assis (1839–1908) | New translation for this project from the first edition, Rio de Janeiro: H. Garnier, 1899 | https://digital.bbm.usp.br/handle/bbm/4828 |
| "The Lady with the Dog" | Anton Chekhov (1860–1904) | New translation for this project from *Polnoe sobranie sochinenii*, 2nd ed., vol. XII, St Petersburg: A. F. Marx, 1903 | https://archive.org/details/polnoesobraneso00chekgoog |
| *Hyakunin Isshu* (*Single Songs of a Hundred Poets*) | the poets (7th–13th c.), compiled by Fujiwara no Teika (d. 1241) | Clay MacCauley (1843–1925), "Hyakunin-Isshu: Literal Translations into English, with Renderings according to the Original Metre", *Transactions of the Asiatic Society of Japan*, vol. XXVII pt IV, Tokyo, 1899 | https://archive.org/details/in.gov.ignca.26034 |
| *Tirukkural* | Tiruvalluvar (traditionally 1st–5th c. CE) | G. U. Pope (1820–1908), *The 'Sacred' Kurral of Tiruvalluva-Nâyanâr*, London: W. H. Allen, 1886 | https://archive.org/details/tiruvalluvanayan00tiruuoft |
| *The Gulistan, or Rose Garden* | Saadi (d. 1291/92) | Francis Gladwin (d. 1812 or 1813), *The Gulistan or Rose Garden*, Boston: Ticknor and Fields, 1865 | https://archive.org/details/gulistanorrosega00sadi |
| *A Geographical Historie of Africa* | Leo Africanus (16th c.) | John Pory (d. 1636), London: Georg. Bishop, 1600 (EEBO-TCP transcription, CC0) | https://github.com/textcreationpartnership/A05331 |
| *The Confessions* (book X) | Augustine of Hippo (d. 430) | E. B. Pusey (1800–1882), *The Confessions of S. Augustine*, revised from a former translation, Oxford: J. H. Parker, 1840 | https://archive.org/details/cu31924079583476 |
| *Simple Verses* (*Versos sencillos*) | José Martí (1853–1895) | New translation for this project from the first edition, New York: Louis Weiss, 1891 | https://poesi.as/JoseMartiVersosSencillos-17foto.htm |
| *Royal Commentaries of the Incas* | Garcilaso de la Vega, el Inca (d. 1616) | Clements R. Markham (d. 1916), *First Part of the Royal Commentaries of the Yncas*, vol. I, London: Hakluyt Society, 1869 | https://archive.org/details/no41works01hakluoft |
| *Hikayat Abdullah* | Abdullah bin Abdul Kadir, Munshi (1796–1854) | J. T. Thomson (1821–1884), *Translations from the Hakayit Abdulla*, London: Henry S. King, 1874 (Abdullah's own words only) | https://archive.org/details/translationsfrom00abdu |
| *Eugene Onegin* | Alexander Pushkin (d. 1837) | Henry Spalding (d. 1907), *Eugene Onéguine*, London: Macmillan, 1881 | https://archive.org/details/eugeneonguinear00spalgoog |
| *Pan Tadeusz* | Adam Mickiewicz (1798–1855) | New translation for this project from the first edition, Paris: Alexander Jełowicki, 1834 | https://pl.wikisource.org/wiki/Pan_Tadeusz_(wyd._1834) |
| *The Chemical History of a Candle* | Michael Faraday (1791–1867) | Original English text, ed. William Crookes (1832–1919), London: Chatto & Windus, 1908 | https://www.gutenberg.org/ebooks/14474 |

### Flett's shelves

| Work | Author (dates) | Translation or edition used | Source |
|---|---|---|---|
| *The Orkneyinga Saga* | anonymous (Iceland, c. 1200) | Jón A. Hjaltalín (d. 1908) and Gilbert Goudie (1843–1918), ed. Joseph Anderson (d. 1916), Edinburgh: Edmonston and Douglas, 1873 | https://archive.org/details/orkneyingasaga00goudgoog |
| *A Tour through the Islands of Orkney and Schetland* | George Low (1747–1795) | Original English text, introduction by Joseph Anderson (d. 1916), Kirkwall: William Peace & Son, 1879 | https://archive.org/details/b2486612x |
| *The History of the Orkney Islands* | George Barry (1747–1805) | Original English text, 1st ed., Edinburgh: D. Willison, 1805 | https://archive.org/details/10225797bsb |
| "Orkney Folklore. Sea Myths" | W. Traill Dennison (d. 1894) | Original English text, in *The Scottish Antiquary*, vol. V, no. XVII, 1890, ed. A. W. Cornelius Hallen (d. 1899) | https://archive.org/details/scottishantiqua13unkngoog |
| *The Lighthouse* | R. M. Ballantyne (d. 1894) | Original English text, 1st ed., London: James Nisbet, 1865 | https://archive.org/details/lighthouse00ballgoog |
| *An Account of the Bell Rock Light-House* | Robert Stevenson (d. 1850) | Original English text, 1st ed., Edinburgh: Archibald Constable, 1824 | https://archive.org/details/stevensonbell1824stev |
| Scott's lighthouse-yacht diary, August 1814, in *Memoirs of the Life of Sir Walter Scott* | Walter Scott (d. 1832) | Original English text, ed. J. G. Lockhart (1794–1854), vol. III, Edinburgh: Robert Cadell, 1837 | https://archive.org/details/memoirsoflifeofs03lockuoft |
| *A Brief Description of Orkney, Zetland, Pightland-Firth & Caithness* | John Brand (d. 1738) | Original English text, 1st ed., Edinburgh: George Mosman, 1701 | https://archive.org/details/bim_eighteenth-century_a-brief-description-of-o_brand-john_1701 |
| *A Description of the Isles of Orkney* | James Wallace (1642–1688) | Original English text, published by his son, Edinburgh: John Reid, 1693; read from the verbatim reprint ed. John Small (d. 1886), Edinburgh: William Brown, 1883 | https://archive.org/details/adescriptionisl00wallgoog |
| *Foot-Prints of the Creator: or, the Asterolepis of Stromness* | Hugh Miller (1802–1856) | Original English text, London: Johnstone and Hunter, 1849 | https://archive.org/details/footprintscreat00millgoog |
| *Fauna Orcadensis* | George Low (1747–1795) | Original English text, ed. William Elford Leach (d. 1836), Edinburgh: George Ramsay for Archibald Constable, 1813 | https://archive.org/details/faunaorcadensiso00lowg |
| *Narrative of an Expedition to the Shores of the Arctic Sea in 1846 and 1847* | John Rae (1813–1893) | Original English text, 1st ed., London: T. & W. Boone, 1850 | https://archive.org/details/india.history.resource.40888 |
| *Hudson's Bay; or, Every-Day Life in the Wilds of North America* | R. M. Ballantyne (d. 1894) | Original English text, Edinburgh, 1848 | https://archive.org/details/hudsonsbayorever00ball |
| *The Heimskringla; or, Chronicle of the Kings of Norway*, vol. I | Snorri Sturluson (d. 1241) | Samuel Laing (d. 1868), London: Longman, Brown, Green, and Longmans, 1844 | https://archive.org/details/heimskringlaorch00snor |
| *Summers and Winters in the Orkneys* | Daniel Gorrie (d. 1893) | Original English text, 1st ed., London: Hodder and Stoughton, 1868 | https://archive.org/details/summersandwinte00gorrgoog |

## Fonts

See `THIRD_PARTY_NOTICES.md` § 1.
