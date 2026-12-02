#include "frontend/rules.h"

#include <string.h>

#include "ilc/bridge_abi.h"
#include "menu/model.h"

namespace ilc::frontend {

uint32_t commands(bool player1, uint8_t mode, bool prompt_ready, const seat_edges& e)
{
    const auto pressed = [&](uint32_t a) { return (e.pressed & (1u << a)) != 0; };
    const auto again = [&](uint32_t a) { return ((e.pressed | e.repeated) & (1u << a)) != 0; };
    const auto held = [&](uint32_t a) { return (e.held & (1u << a)) != 0; };
    uint32_t c = 0;
    if (mode == menu::MODE_CLOSED) {
        if (pressed(ILC_ACTION_BATTLE_MENU) || (player1 && pressed(ILC_ACTION_CONFIRM) && !prompt_ready)) {
            c |= CMD_OPEN;
        }
        if (pressed(ILC_ACTION_PARTY)) {
            c |= CMD_PARTY;
        }
        // A fresh UP or DOWN alone opens the character selector.
        const bool up = pressed(ILC_ACTION_MENU_UP) && !held(ILC_ACTION_MENU_DOWN);
        const bool down = pressed(ILC_ACTION_MENU_DOWN) && !held(ILC_ACTION_MENU_UP);
        if (up != down) {
            c |= CMD_SELECT;
        }
        return c;
    }
    if (pressed(ILC_ACTION_BATTLE_MENU)) {
        return CMD_CLOSE;  // the open button closes again; nothing else this beat
    }
    // A held direction repeats; the opposite direction held cancels it.
    uint32_t vertical = 0;
    if (again(ILC_ACTION_MENU_UP) && !held(ILC_ACTION_MENU_DOWN) && !again(ILC_ACTION_MENU_DOWN)) {
        vertical = CMD_UP | (pressed(ILC_ACTION_MENU_UP) ? 0u : uint32_t{CMD_REPEAT});
    } else if (again(ILC_ACTION_MENU_DOWN) && !held(ILC_ACTION_MENU_UP) && !again(ILC_ACTION_MENU_UP)) {
        vertical = CMD_DOWN | (pressed(ILC_ACTION_MENU_DOWN) ? 0u : uint32_t{CMD_REPEAT});
    }
    const bool left = again(ILC_ACTION_MENU_LEFT);
    const bool right = again(ILC_ACTION_MENU_RIGHT);
    if (mode == menu::MODE_LIST) {
        // P1's LB/RB are bound to its MENU_LEFT/RIGHT.
        const bool back_page = left || (!player1 && pressed(ILC_ACTION_TARGET_PREV));
        const bool next_page = right || (!player1 && pressed(ILC_ACTION_TARGET_NEXT));
        if (back_page && !next_page) {
            c |= CMD_PAGE_UP;
        } else if (next_page && !back_page) {
            c |= CMD_PAGE_DOWN;
        } else {
            c |= vertical;  // a page jump wins over a step in the same beat
        }
        if ((c & (CMD_UP | CMD_DOWN)) == 0) {
            c &= ~static_cast<uint32_t>(CMD_REPEAT);
        }
    } else {
        c |= vertical;
        const bool prev = pressed(ILC_ACTION_TARGET_PREV);
        const bool next = pressed(ILC_ACTION_TARGET_NEXT);
        if (prev && !next) {
            c |= CMD_GROUP_PREV;
        } else if (next && !prev) {
            c |= CMD_GROUP_NEXT;
        } else if (!prev && !next) {
            if (left && !right) {
                c |= CMD_GROUP_PREV;
            } else if (right && !left) {
                c |= CMD_GROUP_NEXT;
            }
        }
    }
    if (pressed(ILC_ACTION_CONFIRM)) {
        c |= CMD_CONFIRM;
    }
    if (pressed(ILC_ACTION_CANCEL)) {
        c |= CMD_BACK;
    }
    return c;
}

uint32_t selector_build(selector* s, uint8_t kind, const selector_in& in)
{
    const uint16_t keep = s->kind == kind && s->count > 0 && s->index < s->count ? s->member[s->index] : SEL_NO_MEMBER;
    const bool fresh = s->kind != kind;
    s->kind = kind;
    s->count = 0;
    s->index = 0;
    memset(s->member, 0xFF, sizeof(s->member));
    if (kind == SEL_NONE) {
        return 0;
    }
    for (uint32_t k = 0; k < SELECTOR_SLOTS; ++k) {
        const selector_member& m = in.slot[k];
        if (m.member >= SEL_REGULARS || m.able == 0) {
            continue;  // story guests, empty slots and members that cannot lead (KO, Stone) are never offered
        }
        const bool mine = m.member == in.own;
        const bool held_by_other = m.holder != SEL_NO_SEAT && m.holder != in.seat;
        bool ok = true;
        if (kind == SEL_KO) {
            ok = !mine && !held_by_other;  // a KO body is never handed to another seat
        } else if (held_by_other) {
            ok = in.own_able != 0;  // an exchange hands the seat's own character over: it must be able to lead
        }
        if (ok) {
            s->member[s->count++] = m.member;
        }
    }
    const uint16_t start = fresh ? in.own : keep;
    for (uint8_t k = 0; k < s->count; ++k) {
        if (s->member[k] == start) {
            s->index = k;
        }
    }
    return s->count;
}

int32_t selector_command(selector* s, uint32_t cmds, uint16_t* chosen)
{
    *chosen = SEL_NO_MEMBER;
    if (s->kind == SEL_NONE) {
        return SELE_NONE;
    }
    if ((cmds & (CMD_CLOSE | CMD_BACK)) != 0) {
        if (s->kind == SEL_KO) {
            return SELE_NONE;  // the KO recovery cannot be dismissed
        }
        selector_close(s);
        return SELE_CLOSED;
    }
    if ((cmds & CMD_CONFIRM) != 0) {
        if (s->count == 0) {
            return SELE_NONE;
        }
        *chosen = s->member[s->index];
        if (s->kind != SEL_KO) {
            selector_close(s);
        }
        return SELE_CHOSEN;
    }
    if (s->count > 0 && (cmds & (CMD_UP | CMD_DOWN)) != 0) {
        const uint32_t n = s->count;
        const bool up = (cmds & CMD_UP) != 0;
        if ((cmds & CMD_REPEAT) != 0 && (up ? s->index == 0 : s->index + 1u >= n)) {
            return SELE_NONE;
        }
        s->index = static_cast<uint8_t>(up ? (s->index + n - 1) % n : (s->index + 1u) % n);
        return SELE_MOVED;
    }
    return SELE_NONE;
}

void selector_close(selector* s)
{
    s->kind = SEL_NONE;
    s->count = 0;
    s->index = 0;
    memset(s->member, 0xFF, sizeof(s->member));
}

void suspension_begin(suspension* s, uint8_t source, uint32_t roles, uint64_t now)
{
    s->suspended = 1;
    s->source = source;
    s->observed_open = 0;
    s->roles = roles;
    s->since = now;
    s->open_since = 0;
    s->close_since = 0;
}

void suspension_clear(suspension* s)
{
    memset(s, 0, sizeof(*s));
}

int32_t suspension_step(suspension* s, const screen_in& in, uint64_t now)
{
    if (in.settling != 0) {
        s->open_since = 0;
        if (s->suspended != 0) {
            suspension_clear(s);
            return SE_ABORTED;
        }
        return SE_NONE;
    }
    if (s->suspended != 0 && in.roles != s->roles) {
        suspension_clear(s);  // someone else controls a character now: menu positions mean nothing
        return SE_ABORTED;
    }
    if (in.native_open != 0) {
        if (in.party_transfer != 0) {
            return SE_NONE;  // the Party request decides whether this is its screen
        }
        if (s->suspended != 0) {
            s->observed_open = 1;
            s->close_since = 0;
            return SE_NONE;
        }
        if (s->open_since == 0) {
            s->open_since = now;
            return SE_NONE;
        }
        if (now - s->open_since < ADOPT_MS) {
            return SE_NONE;
        }
        suspension_begin(s, SRC_EXTERNAL, in.roles, now);
        s->observed_open = 1;
        return SE_SUSPENDED;
    }
    s->open_since = 0;
    if (s->suspended == 0 || in.party_transfer != 0 || s->observed_open == 0) {
        return SE_NONE;
    }
    if (in.modal != 0 || in.control == 0) {
        s->close_since = 0;  // closed into a modal or scripted moment: not back to play yet
        return SE_NONE;
    }
    if (s->close_since == 0) {
        s->close_since = now;
        return SE_NONE;
    }
    if (now - s->close_since >= RESUME_MS) {
        suspension_clear(s);
        return SE_RESUMED;
    }
    return SE_NONE;
}

uint8_t presenter_mode_of(const presenter_in& in)
{
    if (in.live != 0) {
        return PM_RUN;
    }
    if (in.settling != 0 || in.down != 0 || in.party_busy != 0) {
        return PM_IDLE;
    }
    if (in.suspended != 0) {
        return in.source != SRC_PARTY || in.observed_open != 0 ? PM_HOLD : PM_IDLE;
    }
    return in.native_open != 0 ? PM_HOLD : PM_IDLE;
}

uint8_t p1_arm_step(p1_arm* s, const p1_arm_in& in, uint64_t now)
{
    const bool failed = in.failed_ms != 0 &&
                        (now >= in.failed_ms ? now - in.failed_ms <= P1_FAILED_MS : in.failed_ms - now <= P1_FAILED_MS);
    const auto within = [now](uint64_t t, uint64_t limit) {
        return t != 0 && (now >= t ? now - t <= limit : t - now <= limit);
    };
    // False for longer than P1_LIVE_HOLD_MS ends it.
    const bool overlay = within(in.live_last, P1_LIVE_HOLD_MS);
    const bool keep = in.wanted != 0 && in.live != 0 && in.layer != 0 && !failed && overlay;
    const uint32_t now_s = static_cast<uint32_t>(now / 1000);
    uint8_t ev = PA_NONE;
    if (in.gave_back != 0) {
        ++s->holds;
        s->decay_base_s = now_s;
        if (s->holds >= P1_HOLDS_MAX) {
            s->latched = 1;
            ev = PA_LATCHED;
        } else {
            const uint32_t doublings = s->holds - 1;   // 5 s, 10 s, 20 s
            s->hold_until = now + (P1_HOLD_MS << doublings);
            ev = PA_HELD;
        }
    } else if (s->armed != 0 && in.vanilla_race != 0) {
        // Race: vanilla wins for seat 0 with one short fixed hold.
        const uint64_t until = now + P1_RACE_HOLD_MS;
        s->hold_until = s->hold_until > until ? s->hold_until : until;
        ev = PA_HELD;
    }
    // Only a screen that opens over an armed P1 earns the quick re-arm, for P1_QUICK_MS after it closes.
    // A hold always re-arms through the streak.
    if (in.native_up != 0 && s->native_prev == 0) {
        s->quick = s->armed;
        s->quick_until = 0;
    } else if (in.native_up == 0 && s->native_prev != 0) {
        if (s->armed != 0) {
            s->quick = 0;
        }
        s->quick_until = now + P1_QUICK_MS;
    }
    s->native_prev = in.native_up != 0 ? 1 : 0;
    if (ev != PA_NONE || failed || s->latched != 0 || now < s->hold_until ||
        (in.native_up == 0 && s->quick_until != 0 && now > s->quick_until)) {
        s->quick = 0;
    }
    if (s->armed != 0) {
        if (!keep || ev != PA_NONE) {
            s->armed = 0;
            s->armed_ms = 0;
            ++s->disarms;
            if (ev == PA_NONE) {
                ev = PA_DISARMED;
            }
        } else if (s->holds != 0 && s->latched == 0) {
            // Ten minutes armed without a give-back forgets one give-back.
            const uint32_t armed_s = static_cast<uint32_t>(s->armed_ms / 1000);
            const uint32_t base = armed_s > s->decay_base_s ? armed_s : s->decay_base_s;
            if (now_s >= base && static_cast<uint64_t>(now_s - base) * 1000u >= P1_DECAY_MS) {
                --s->holds;
                s->decay_base_s = now_s;
            }
        }
    } else if (ev == PA_NONE && s->latched == 0 && keep && within(in.live_last, P1_LIVE_FRESH_MS) && in.drawn_ok != 0 &&
               now >= s->hold_until && in.native_up == 0 && in.live_since != 0 && now >= in.live_since &&
               (s->quick != 0 || now - in.live_since >= P1_ARM_MS)) {
        s->armed = 1;
        s->armed_ms = now != 0 ? now : 1;
        s->quick = 0;
        ++s->arms;
        ev = PA_ARMED;
    }
    if (ev != PA_NONE) {
        s->last_event = ev;
    }
    return ev;
}

uint32_t p1_arm_why(const p1_arm& s, const p1_arm_in& in, uint64_t now)
{
    if (s.armed != 0) {
        return 0;
    }
    const auto within = [now](uint64_t t, uint64_t limit) {
        return t != 0 && (now >= t ? now - t <= limit : t - now <= limit);
    };
    uint32_t why = 0;
    why |= in.native_up != 0 ? PW_NATIVE_UP : 0u;
    why |= now < s.hold_until ? PW_HOLD : 0u;
    why |= s.latched != 0 ? PW_LATCHED : 0u;
    why |= in.drawn_ok == 0 ? PW_NOT_DRAWN : 0u;
    const bool streak = in.live_since != 0 && now >= in.live_since && now - in.live_since >= P1_ARM_MS;
    why |= in.live_since == 0 || (!streak && s.quick == 0) ? PW_STREAK : 0u;
    why |= in.live == 0 ? PW_PRESENTER : 0u;
    why |= in.layer == 0 ? PW_LAYER : 0u;
    why |= !within(in.live_last, P1_LIVE_FRESH_MS) ? PW_OVERLAY : 0u;
    why |= within(in.failed_ms, P1_FAILED_MS) ? PW_FAILED : 0u;
    why |= in.wanted == 0 ? PW_UNWANTED : 0u;
    return why;
}

bool vanilla_blocked(const block_in& in)
{
    return in.forced != 0 && in.arming != 0 && in.latched == 0 && in.overlay_ok != 0 && in.tables_ok != 0 &&
           in.lifted == 0;
}

bool floor_step(block_floor* f, bool field, bool owned, uint64_t now)
{
    const uint64_t dt = f->last_ms != 0 && now >= f->last_ms ? now - f->last_ms : 0;
    f->last_ms = now != 0 ? now : 1;
    if (owned) {
        f->unowned_ms = 0;
        f->lifted = 0;
        return false;
    }
    if (field) {
        f->unowned_ms += dt;
    }
    if (f->unowned_ms > P1_BLOCK_FLOOR_MS) {
        f->lifted = 1;
    }
    return f->lifted != 0;
}

bool p1_latch_step(p1_latch* l, const latch_in& in, uint64_t now)
{
    if (in.blocked == 0 || in.native_up != 0) {
        l->at = 0;
        return false;
    }
    if (l->at != 0 && (now < l->at || now - l->at > P1_LATCH_MS)) {
        l->at = 0;
        ++l->expired;
    }
    if (in.owned == 0) {
        if (in.cancel != 0) {
            l->at = 0;
        } else if (in.press != 0) {
            if (l->at == 0) {
                ++l->latched;
            }
            l->at = now != 0 ? now : 1;
        }
        return false;
    }
    if (l->at == 0) {
        return false;
    }
    if (in.press != 0 || in.cancel != 0) {
        l->at = 0;   // this beat's own press decides
        return false;
    }
    if (in.closed == 0) {
        return false;
    }
    l->at = 0;
    ++l->fired;
    return true;
}

bool party_begin(party_request* p, uint8_t seat, uint64_t now)
{
    if (p->state != PR_IDLE || seat == 0) {
        return false;
    }
    p->state = PR_PENDING;
    p->seat = seat;
    p->drain = 0;
    p->started = now;
    p->deadline = now + PARTY_TIMEOUT_MS;
    return true;
}

void party_cancel(party_request* p, uint8_t reason)
{
    if (p->state == PR_IDLE) {
        return;
    }
    p->state = PR_IDLE;
    p->drain = 0;
    p->last = reason;
}

party_out party_step(party_request* p, const party_in& in, uint64_t now)
{
    party_out out = {};
    if (p->state == PR_IDLE) {
        return out;
    }
    if (in.tree_active != 0) {
        p->drain = 1;
    } else if (p->drain != 0 && in.native_open == 0) {
        p->drain = 0;
    }
    if (p->state == PR_PULSED && in.native_open != 0 && in.paused == 0 && in.tree_active == 0 && p->drain == 0) {
        p->state = PR_IDLE;
        p->last = PRR_OPENED;
        out.result = PRR_OPENED;
        return out;
    }
    uint8_t cancel = PRR_NONE;
    if (in.paused != 0) {
        cancel = PRR_CANCEL_PAUSE;
    } else if (in.native_open != 0 && in.tree_active == 0 && p->drain == 0) {
        cancel = PRR_CANCEL_UNEXPECTED;
    } else if (in.modal != 0) {
        cancel = PRR_CANCEL_MODAL;
    } else if (in.gate_ok == 0) {
        cancel = PRR_CANCEL_GATE;
    } else if (now >= p->deadline) {
        cancel = PRR_CANCEL_TIMEOUT;
    }
    if (cancel != PRR_NONE) {
        party_cancel(p, cancel);
        out.result = cancel;
        return out;
    }
    if (in.tree_active != 0 || p->drain != 0 || p->state == PR_PULSED || in.wait_owned != 0) {
        return out;  // the command tree closes first, then Wait gives its pause back, then one pulse
    }
    p->state = PR_PULSED;
    out.pulse = 1;
    return out;
}

bool recovery_step(recovery* r, bool party_down, bool native_open, uint64_t now)
{
    if (party_down) {
        r->latched = 1;
        r->up_since = 0;
        r->close_since = 0;
        r->observed = static_cast<uint8_t>(r->observed | (native_open ? 1 : 0));
        return true;
    }
    if (r->latched == 0) {
        return false;
    }
    if (r->up_since == 0) {
        r->up_since = now;
    }
    if (native_open) {
        r->observed = 1;
        r->close_since = 0;
        return true;
    }
    if (r->observed == 0) {
        if (now - r->up_since >= RECOVERY_QUIET_MS) {
            memset(r, 0, sizeof(*r));
            return false;
        }
        return true;
    }
    if (r->close_since == 0) {
        r->close_since = now;
        return true;
    }
    if (now - r->close_since >= RESUME_MS) {
        memset(r, 0, sizeof(*r));
        return false;
    }
    return true;
}

}
