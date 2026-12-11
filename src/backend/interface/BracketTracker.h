#pragma once

#include <QHash>
#include <QString>

#include <array>
#include <cstddef>
#include <functional>

namespace osk::backend {

// Modifier keys held down around a target key press (a "bracket").
//
// The modifier is pressed just before the target key and released just after it, so no
// modifier is held while the key is merely armed. Two target keys can be down at the same
// time (a mouse hold plus an assistive-technology activation), so the brackets are
// reference counted and each held key remembers which modifiers it engaged:
//   - the second key's release cannot drop the first key's modifier;
//   - a modifier toggled off while a key is held is still released with that key.
//
// The platform mapping and the injection mechanism are supplied by the caller, so the X11
// backend passes keycodes and the portal backend passes keysyms.
class BracketTracker {
public:
    enum Bit : unsigned int {
        Shift = 1u << 0,
        Ctrl = 1u << 1,
        Alt = 1u << 2,
        Super = 1u << 3,
    };

    // Platform code for a modifier (X11 keycode, portal keysym, ...). 0 means "cannot map".
    using CodeFor = std::function<unsigned long(Bit)>;
    // Press (true) or release (false) the code; returns false when injection failed. The
    // bit is passed so the backend can name the modifier in its logging.
    using Inject = std::function<bool(Bit bit, unsigned long code, bool press)>;

    // Press the brackets requested for keyId. resolve() is called only for a modifier that
    // is not down yet; a modifier that cannot be resolved or injected is skipped, and is
    // not remembered for this key.
    void press(const QString& keyId, unsigned int requested, const CodeFor& resolve,
               const Inject& inject) {
        unsigned int engaged = 0;
        for (const Bit bit : kPressOrder) {
            if ((requested & bit) == 0) continue;
            Slot& slot = slotFor(bit);
            if (slot.count == 0) {
                const unsigned long code = resolve(bit);
                if (code == 0) continue;
                if (!inject(bit, code, true)) continue;
                slot.code = code;
            }
            ++slot.count;
            engaged |= bit;
        }
        if (engaged != 0) m_perKey[keyId] |= engaged;
    }

    // Release the brackets engaged for keyId, in reverse press order. A release for a key
    // that was never bracketed (or was already released) does nothing.
    void release(const QString& keyId, const Inject& inject) {
        const auto it = m_perKey.find(keyId);
        if (it == m_perKey.end()) return;
        const unsigned int engaged = it.value();
        m_perKey.erase(it);
        for (const Bit bit : kReleaseOrder) {
            if ((engaged & bit) == 0) continue;
            Slot& slot = slotFor(bit);
            if (slot.count == 0) continue;
            if (--slot.count != 0) continue;
            const unsigned long code = slot.code;
            slot.code = 0;
            if (code != 0) inject(bit, code, false);
        }
    }

    // Release every bracket: hide, deactivate, pointer-grab loss, capability loss, shutdown.
    void releaseAll(const Inject& inject) {
        m_perKey.clear();
        for (const Bit bit : kReleaseOrder) {
            Slot& slot = slotFor(bit);
            const unsigned long code = slot.code;
            slot.count = 0;
            slot.code = 0;
            if (code != 0) inject(bit, code, false);
        }
    }

    bool isDown(Bit bit) const { return slotFor(bit).count > 0; }
    int count(Bit bit) const { return slotFor(bit).count; }
    unsigned long code(Bit bit) const { return slotFor(bit).code; }
    bool hasHeldKey(const QString& keyId) const { return m_perKey.contains(keyId); }

private:
    struct Slot {
        unsigned int count = 0;
        unsigned long code = 0;
    };

    static constexpr std::array<Bit, 4> kPressOrder{Bit::Shift, Bit::Ctrl, Bit::Alt, Bit::Super};
    static constexpr std::array<Bit, 4> kReleaseOrder{Bit::Super, Bit::Alt, Bit::Ctrl, Bit::Shift};

    static std::size_t indexOf(Bit bit) {
        switch (bit) {
        case Bit::Shift: return 0;
        case Bit::Ctrl: return 1;
        case Bit::Alt: return 2;
        case Bit::Super: break;
        }
        return 3;
    }
    Slot& slotFor(Bit bit) { return m_slots[indexOf(bit)]; }
    const Slot& slotFor(Bit bit) const { return m_slots[indexOf(bit)]; }

    std::array<Slot, 4> m_slots{};
    QHash<QString, unsigned int> m_perKey;
};

} // namespace osk::backend
