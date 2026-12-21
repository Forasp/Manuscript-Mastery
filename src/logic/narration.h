// THE NARRATION (docs/narration.md): when a recorded line plays, and what is done with it while it does. Kept apart from the
// engine so mm_tests can check it. Presentation only, but for what has been heard, which the body keeps (OP_HEARD).
//
// Data: voice_lines.json (generated: the lines, their timed captions, the works that bring them) and voice_rules.json (by
// hand: the timing, the places, the events, the gates). Three things OFFER a line:
//   * a WORK: one of its volumes is closed after reading -- or, after a long quiet, shelved
//   * a PLACE: the keeper comes to stand there, once an arrival; or a whole room, its ENTRANCE: the keeper comes into it
//   * an EVENT: a condition comes to hold, a thing is used, a thing is set down
// An offered line QUEUES, in the order of the triggers, and speaks as soon as it may: never while the keeper is busy (reading, a
// menu, a puzzle, a curse), and never over another line, sounding or held -- it follows that one `follow_ms` after its end.
// At most `queue` wait (an ending always finds room); one that finds none, or whose place the keeper has left, is let go
// unheard, and may come again.
// Which of the offer's lines: the first not heard this run, nor waiting already, whose gates hold. A line with a SECOND version plays one or the
// other all through a run, and the other in the next.
#pragma once
#include "conditions.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace mm {

struct Catalog;
struct JDoc;
struct JVal;

struct VoiceCue { int32_t ms; std::string text; };
struct VoiceLine {
    std::string id;                    // the clip's name too
    uint32_t hash = 0;                 // fact_hash(id): what "heard" records
    int32_t ms = 0;
    int32_t second = -1;               // its second version (a line index)
    std::vector<VoiceCue> cues;
};
struct VoiceUse {                      // a line as a work, a place or an event plays it: its gates
    int32_t line = -1;
    bool later = false;                // on a later arrival than the first
    int32_t when = -1;                 // condition root
    int32_t open_room = -1;            // a room (catalogue index) that must have been entered
    int32_t found = -1, not_found = -1;   // an item (catalogue index) taken up at least once / never yet
    bool of_books = false;             // only for some books of the work (data "books": "<id>", its volumes "<id>.vN") ...
    std::vector<int32_t> items;        // ...these (catalogue indices, ascending)
};
enum VoiceKind : uint8_t { VOICE_WORK, VOICE_PLACE, VOICE_EVENT };
enum VoiceTurn : uint8_t { TURN_ANY = 0, TURN_FIRST, TURN_GREEN, TURN_TOGETHER };   // the run: not begun at a Turning; at one; at Turn Together
struct VoiceGroup {
    std::string id;
    VoiceKind kind = VOICE_WORK;
    int32_t room = -1;                 // a place's (catalogue index)
    std::vector<VoiceUse> uses;
    // a place
    std::vector<std::string> near_;    // objects by name: near any of them
    int32_t radius_mm = 2500, height_mm = 2500;   // level, and up or down from it
    bool entrance = false;             // the room itself, by whichever door; a game taken up in it counts, until its first line is heard
                                       // (the room's SPOTS then wait spot_gap_ms after it, and come on the next arrival at them)
    int32_t from_above_mm = 0;         // only just come down from at least this far above it
    int32_t dwell_ms = 0, settle_ms = 0;          // stood there this long; `when` has held this long
    int32_t when = -1;                 // a place's condition; an event's: it comes to hold
    // an event
    std::string use_of;                // an object used (its count goes up)
    int32_t set_down = -1;             // an item (catalogue index) leaves the keeper's hands
    int32_t delay_ms = 0;
    VoiceTurn turn = TURN_ANY;
    bool ending = false;
    bool first = false;                // a set_down's: while its thing is in the keeper's hands and its line is to come, no other speaks
};
struct VoiceTiming {
    int32_t follow_ms = 8000, quiet_ms = 600000, calm_ms = 1500, read_ms = 3000, away_ms = 60000, hush_ms = 180000,
            puzzle_ms = 12000, held_max_ms = 120000, fade_ms = 250, spot_gap_ms = 180000;
};
struct VoiceData {
    std::vector<VoiceLine> lines;
    std::vector<VoiceGroup> groups;
    VoiceTiming t;
    int32_t queue = 4;                 // how many may wait
    bool shelving = true;              // a volume shelved after quiet_ms brings a line too
    bool on_by_default = true;
    bool turning_waits = true;         // the Turning holds its dark until an ending's line has been said
    int32_t turning_waits_max_ms = 240000;
    std::vector<int32_t> quiet_rooms;  // catalogue indices: nothing is said in them
    std::unordered_map<std::string, int32_t> line_by_id;
    std::vector<int16_t> item_group;   // by catalogue item: the work it brings (a group index), -1 none, -2 a quiet book
    void clear() { *this = VoiceData{}; }
    int group_of_item(int item) const { return item >= 0 && item < int(item_group.size()) ? item_group[size_t(item)] : -1; }
    int find_group(const char* id) const;
    int find_line(const char* id) const;
    int find_line_hash(uint32_t hash) const;           // -1 none
    int group_of_line(int line) const;                 // the rule group that says it (a second version: its first's), -1 none
};
bool load_voice_lines(Catalog& cat, const JDoc& d, const JVal* v, char* err);   // after the items (Catalog pass 4)
bool load_voice_rules(Catalog& cat, const JDoc& d, const JVal* v, char* err);   // after the lines

// What the narration asks of the world, and what it does to the speakers and the screen.
struct NarrationWorld {
    virtual ~NarrationWorld() = default;
    virtual bool cond(int root) const = 0;
    virtual bool room_seen(int room) const = 0;
    virtual bool item_found(int item) const = 0;
    virtual bool in_hands(int item) const = 0;         // held, or in the stack
    virtual bool heard(uint32_t line) const = 0;       // this run, as the body keeps it
    virtual int  version() const = 0;                  // this run's: 0 not settled, 1 the first versions, 2 the second
    virtual int  next_version() const = 0;             // 1 or 2: what the next unsettled run plays
    virtual VoiceTurn turn() const = 0;                // TURN_FIRST, TURN_GREEN or TURN_TOGETHER
};
enum VoiceState : uint8_t { VS_GONE = 0, VS_WAITING, VS_SOUNDING, VS_PAUSED, VS_FAILED };   // (the engine's SHOT_*)
struct NarrationOut {
    virtual ~NarrationOut() = default;
    virtual int  play(const VoiceLine& l) = 0;         // a handle, 0 refused
    virtual void pause(int h, bool on, int fade_ms, int from_ms) = 0;
    virtual void stop(int h, int fade_ms) = 0;
    virtual int  state(int h) = 0;
    virtual int  ms(int h) = 0;
    virtual int  caption(int id, const char* text, int ms) = 0;   // the next words: in the place of caption `id`, 0 none is up
    virtual void caption_end(int id) = 0;
    virtual void mark_heard(uint32_t line, int version) = 0;   // version 0: the line has no second one
    virtual void speaking(bool on) = 0;                // the music under it
};

struct NarrationFrame {
    float dt_ms = 0.f;
    bool on = true;                    // the player's switch
    bool running = true;               // the game is being played (not the title, not paused): the clocks run
    bool busy = false;                 // reading, a menu, a curse: nothing is said
    bool puzzle = false;               // a puzzle is being worked this frame
    bool turning = false;              // the house is turning: only an ending's line may still come
    int room = -1;                     // the keeper's (catalogue index)
};

class Narration {
public:
    explicit Narration(const VoiceData& d) : d_(d) {}
    void reset();                                      // another world: nothing waiting, nothing sounding (its clocks run on)
    // ---- what happened ----
    void book_closed(int item, int read_ms, const NarrationWorld& w);
    void book_shelved(int item, const NarrationWorld& w);
    bool offer(int group, int item, int visits, const NarrationWorld& w);   // false: nothing to say, or no room to wait
    // a place, each frame: near it (level and height), how far above it the keeper has lately been
    void place(int group, bool near_now, int above_mm, float dt_ms, const NarrationWorld& w);
    void event(int group, const NarrationWorld& w);
    void tick(const NarrationFrame& f, const NarrationWorld& w, NarrationOut& out);
    bool stop(NarrationOut& out);                      // the player's key: the line is over, and counts as heard. false: none
    // CO-OP: A LINE THE HOUSE HEARS (docs/multiplayer.md). Another keeper's page began `line` (of rule group `group`, -1
    // unknown); this page says it too, at once, unless a line already sounds here or the switch is off (false: not said).
    // Its sayer keeps the house's record: this page never marks it heard, and it is not stopped for being in another
    // room. Anything waiting here to say the same line lets it go.
    bool hear(int line, int group, bool on, NarrationOut& out);
    // ---- asked by the game and the tests ----
    bool speaking() const { return line_ >= 0; }
    bool ending_holds() const;                         // an ending's line waits or sounds
    int  line() const { return line_; }
    int  line_group() const { return group_; }         // the group of the line sounding or held, -1 none
    bool held() const { return paused_; }              // that line held (a book, a menu)
    int  waiting() const { return queue_.empty() ? -1 : queue_[0].group; }   // the next one's group, -1 none
    int  queued() const { return int(queue_.size()); }
    int  queued_line(int k) const { return queue_[size_t(k)].line; }
    int  pick(int group, int item, int visits, const NarrationWorld& w) const;   // the line it would say, -1 none
    float since_ms() const { return since_; }
    float quiet_for_ms() const { return quiet_; }
    void  debug_clock(float since, float quiet) { since_ = since; quiet_ = quiet; }
private:
    struct Spot { float near_ms = 0.f, away_ms = 0.f, true_ms = 0.f, above_ms = 1e9f, said_ms = 1e9f; bool used = false, here = false, seen = false, was_true = false, put_off = false; int visits = 0; };
    void end(NarrationOut& out, bool heard);
    void note_heard(NarrationOut& out);
    struct Waiting { int group, line, item, visits; float delay; };
    bool waits(int line) const;                        // it is queued, or it is the one sounding
    int  pick_again(const Waiting& q, const NarrationWorld& w) const;
    void let_go(size_t k);                             // out of the queue, unheard
    int  entrance_of(int group) const;                 // a spot's room's entrance (a group index), -1 none
    bool entrance_first(int entrance, const NarrationWorld& w) const;   // it is to come, sounds, or was said a short while ago
    bool any_heard(const VoiceGroup& g, const NarrationWorld& w) const;
    bool begun(int group, const NarrationWorld& w) const;               // a spot whose room has spoken: the keeper has been here before
    bool first_to_come(int group, const NarrationWorld& w) const;
    bool was_heard(const VoiceLine& l, const NarrationWorld& w) const;
    bool gates(const VoiceUse& u, int visits, bool before, const NarrationWorld& w) const;
    const VoiceData& d_;
    std::vector<Spot> spots_;
    std::vector<uint32_t> heard_;                      // this world's, until the body's own record shows them
    std::vector<Waiting> queue_;
    float calm_ = 0.f, hush_ = 0.f, puzzle_ = 0.f;
    float since_ = 1e9f, quiet_ = 0.f;                 // since the last line (never: long ago), and of the quiet that lets shelving speak
    int line_ = -1, base_ = -1, handle_ = 0, cue_ = -1, caption_ = 0, group_ = -1;   // (base_: the line of the rules; line_ may be its second version)
    bool turning_ = false;
    bool paused_ = false, marked_ = false, ducked_ = false;
    float held_ = 0.f, unheard_ms_ = 0.f;
    bool sounded_ = false;                             // the line playing has been heard to sound (not only waited for its clip)
    bool shared_ = false;                              // the line playing is another keeper's (hear): theirs to mark
    std::vector<int> failed_;                          // lines whose clip could not be had (this page): not tried again
};

} // namespace mm
