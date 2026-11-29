Q2 HERO for the Shanling Q2 (Q2 Pod)
====================================

A guitar game played to the music on your card. Pick any song, pick a difficulty, and hit the
notes as they come down three lanes, with Prev, Centre and Next.

INSTALL
1. Copy the .hero folder to the root of the card. On a Mac, press Cmd-Shift-. in Finder to see
   dot-folders.
2. Eject the card and open Library -> Games -> Q2 Hero.

It plays through whatever Q2 Pod plays through: the headphone jack, Bluetooth or a USB DAC.

PLAYING
Choose Play, then a song from the card's folders, then a difficulty.

The first time you pick a song, Q2 Hero listens to it once to find its beat and what sounds on and
between the beats: the drums, the tune and the bass. The notes are charted from that, the way
people chart rhythm games by hand. This takes a few seconds (a progress bar shows it);
after that the chart is kept in .hero/charts and the song opens straight away.

  Prev / Centre / Next   the left, middle and right lanes: press as a note crosses its ring
  Tap the lane           the same, on the touchscreen (one tap plays a chord too)
  Hold the button        on a note with a tail, until the tail ends
  Prev + Next together   a chord (a joined pair of notes)
  Play/Pause             Hero Power, once its meter is half full
  Return                 pause: Resume, Restart, Quit Song, or the speaker
                         for the volume
  Hold Return            leave the game (Q2 Pod's own)

The wheel does nothing while you play, as the buttons sit on it. For the volume, pause and pick
the speaker (or tap it): turn the wheel or slide the bar, then Centre.

In the menus the wheel (or Prev and Next) moves, Centre picks, Return goes back, and you can tap.

SCORING
Each note is 50 points times your multiplier. Ten notes in a row is 2x, twenty is 3x, thirty is
4x. A miss, or a press with no note to hit, ends the streak. Held notes score while you hold them.

The star notes are a Hero phrase: hit all of them and a quarter of the Hero meter fills. From half
full, Play/Pause doubles the multiplier until the meter runs out.

Misses drain the Rock meter on the left. If it empties, the song fails (Options -> Fail: No Fail
turns that off). Stars at the end go by score, five at best. Your best on each song and difficulty
shows in the song list.

DIFFICULTIES
  Easy     the strongest beats; long sung and string notes held (about half the notes)
  Medium   nearly every beat, the off-beats where the music hits them, a few chords, many holds
  Hard     the beats and most off-beats, chords on strong beats; hold Prev or Next while
           tapping the other side
  Expert   the off-beats in full, fills where the music is busy, many chords

No difficulty asks for one button to be pressed faster than about four times a second, or
three times in a row quickly: fast passages move between the buttons instead.

Where someone sings, the notes follow the singing first, syncopated words included; where no one does, the main tune; and
where there's no tune, the bass. The drums keep the pulse in between. The notes sit on the beat,
like a hand-made chart: a part of the song that comes back (a chorus, a verse
sung again) plays as it did the first time, and each part keeps a few rhythms of its own. Where the singer, the lead or the strings hold a note, you hold one. The lanes
move in shapes (a bounce, a zigzag, steps, an anchor on Centre), picked to rise and fall with the
tune where it can be heard. Swing songs are charted on the swing.

Most songs keep one steady tempo, and Q2 Hero finds it and lays the notes on it exactly, as a
charter would. Quiet parts of a song play gently. Q2 Hero hears the tune best in stereo songs,
where the voice sits in the middle. If every note still feels early or late, run Check timing in
Options: it measures your Q2's own delay.

Charts made by an older Q2 Hero are made again the first time each song is picked.

OSU!MANIA MAPS (and Mapperatorinator)
Put an osu!mania map (.osu) in the same folder as a song and Q2 Hero plays it instead of its own
chart; the song screen says "osu! map by ..." when it does. A map belongs to a song if its
AudioFilename is the song's file name, or its own file name starts with the song's (for example
"My Song.mp3" and "My Song [Hard].osu"), or the song is the only one in the folder.

Any osu!mania map works: one you downloaded (from inside its .osz, which is a zip), or one made by
Mapperatorinator, an AI that writes osu! maps from a song (github.com/OliBomby/Mapperatorinator).
It needs a PC with a graphics card, or Google Colab; it can't run on the Q2. Give it the song and
choose gamemode 3 (osu!mania) and 4 keys; then copy the .osu it writes next to the song on the
card. One map gives all four difficulties (the easier ones thinned from it); several maps of the
same song (say, made at difficulty 2, 3, 4 and 5) give each difficulty the one closest to it.

The map is fitted to three buttons: its outer columns are Prev and Next, the middle follows the
map's movement, a chord is Prev + Next (fewer of them on the easier difficulties), held notes stay
held, and the same limits as Q2 Hero's own charts apply (no button pressed again too fast).
Best scores for a map's chart are kept apart from Q2 Hero's own.

AUTOOSU (AI charts on the Q2)
Q2 Hero can have AutoOsu write the charts instead of its own rules. AutoOsu is a neural network
(by Sihun Lee and Dasaem Jeong, github.com/issyun/AutoOsu) that learned from 1,126 osu!mania maps
where mappers put their notes. Against eleven hand-made maps, 95-98% of its notes on Hard and
Expert land where a mapper put one (Q2 Hero's own: 80-92%). It runs on the Q2 itself.

Its trained weights aren't Q2 Hero's to hand out, so you fetch them once:
1. On github.com/issyun/AutoOsu, open the checkpoints folder and download osu_model_v2.pt
   (40 MB).
2. Copy it into this .hero folder on the card, keeping its name.
3. In Options, Charts says AutoOsu. (Set it to Q2 Hero to go back to Q2 Hero's own charts.)

The first time each song is picked, after Listening comes Charting: AutoOsu writes the song's
notes. This takes a while on the Q2 (it is a big network), so it is done once and kept. Press
Return during Charting to play Q2 Hero's own chart this time instead; it will try again next
time. AutoOsu decides where the notes go; Q2 Hero adds the held notes where it hears a voice or
strings hold, as AutoOsu rarely writes held notes. The song screen says "Charted by AutoOsu".
Best scores for AutoOsu's charts are kept apart. An osu!mania map beside a song still comes first.
AutoOsu was made for songs with one steady tempo; songs that change tempo chart less well.

OPTIONS
  Note speed     how fast the notes come down (1 to 5)
  Lefty flip     the lanes mirrored: Next on the left, Prev on the right
  Fail           On, or No Fail
  Effects        the game's own sounds: High, Low or Off
  Charts         who writes the notes: AutoOsu (once its file is in .hero) or Q2 Hero
  Timing         how late your presses count, in ms
  Check timing   press Centre along to 16 clicks and Q2 Hero sets Timing for you

Timing is kept for each output separately: the jack, Bluetooth and USB. Bluetooth headphones lag
behind the sound, so if the notes feel late there, run Check timing with them on.

GOOD TO KNOW
- Any format the Q2 plays works: MP3, FLAC, AAC/M4A, ALAC, Ogg, Opus, WAV, AIFF, APE and more.
- Songs show by the title in their tags, with the artist beside it, or by their file name when
  they have none. Names in any script the Q2 shows (Japanese, Chinese, Korean...) show as the
  Q2's own screens draw them. The tags are kept in .hero/tags.txt, so a folder opens at once the
  next time.
- Left on the menus for five minutes, Q2 Hero closes itself.
- Songs aren't changed. To make Q2 Hero listen to a song again, delete .hero/charts.
- From 1.0: Q2 Hero 1.1 listens to each song again the first time you pick it, as it hears more.
- .hero/hero.log says what happened on the last run, if something goes wrong.
