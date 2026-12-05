#include "backlinedsp/ui/KeyBridge.h"

#include <array>

namespace backlinedsp::ui
{
namespace
{
const std::array<int, 12>& functionCodes()
{
    static const std::array<int, 12> codes{juce::KeyPress::F1Key,  juce::KeyPress::F2Key,  juce::KeyPress::F3Key,
                                           juce::KeyPress::F4Key,  juce::KeyPress::F5Key,  juce::KeyPress::F6Key,
                                           juce::KeyPress::F7Key,  juce::KeyPress::F8Key,  juce::KeyPress::F9Key,
                                           juce::KeyPress::F10Key, juce::KeyPress::F11Key, juce::KeyPress::F12Key};
    return codes;
}

struct Named
{
    int code;
    Key key;
};

const std::array<Named, 13>& namedCodes()
{
    static const std::array<Named, 13> codes{{{juce::KeyPress::pageUpKey, Key::PageUp},
                                              {juce::KeyPress::pageDownKey, Key::PageDown},
                                              {juce::KeyPress::escapeKey, Key::Escape},
                                              {juce::KeyPress::spaceKey, Key::Space},
                                              {juce::KeyPress::returnKey, Key::Enter},
                                              {juce::KeyPress::tabKey, Key::Tab},
                                              {juce::KeyPress::backspaceKey, Key::Backspace},
                                              {juce::KeyPress::deleteKey, Key::Delete},
                                              {juce::KeyPress::leftKey, Key::Left},
                                              {juce::KeyPress::rightKey, Key::Right},
                                              {juce::KeyPress::upKey, Key::Up},
                                              {juce::KeyPress::downKey, Key::Down},
                                              {juce::KeyPress::homeKey, Key::Home}}};
    return codes;
}

int codeOf(Key key)
{
    if (isFunctionKey(key))
        return functionCodes()[static_cast<std::size_t>(static_cast<int>(key) - static_cast<int>(Key::F1))];
    if (isDigitKey(key))
        return '0' + (static_cast<int>(key) - static_cast<int>(Key::Digit0));
    if (isLetterKey(key))
        return 'A' + (static_cast<int>(key) - static_cast<int>(Key::A));
    for (const auto& n : namedCodes())
        if (n.key == key)
            return n.code;
    switch (key)
    {
    case Key::End:
        return juce::KeyPress::endKey;
    case Key::LeftBracket:
        return '[';
    case Key::RightBracket:
        return ']';
    case Key::Comma:
        return ',';
    case Key::Period:
        return '.';
    case Key::Slash:
        return '/';
    default:
        return 0;
    }
}
} // namespace

KeyChord chordFromKeyPress(const juce::KeyPress& key)
{
    KeyChord chord;
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    const auto text = key.getTextCharacter();

    // Corchetes por el carácter: en teclados donde se escriben con AltGr llegan como Ctrl+Alt.
    if (text == '[' || text == ']')
    {
        chord.key = text == '[' ? Key::LeftBracket : Key::RightBracket;
        return chord;
    }

    chord.primary = mods.isCommandDown();
    chord.shift = mods.isShiftDown();
    chord.alt = mods.isAltDown();

    const auto& fs = functionCodes();
    for (std::size_t i = 0; i < fs.size(); ++i)
        if (code == fs[i])
        {
            chord.key = functionKey(static_cast<int>(i) + 1);
            return chord;
        }
    if (code >= '0' && code <= '9')
        chord.key = digitKey(code - '0');
    else if (code >= juce::KeyPress::numberPad0 && code <= juce::KeyPress::numberPad9)
        chord.key = digitKey(code - juce::KeyPress::numberPad0);
    else if ((code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z'))
        chord.key = letterKey(static_cast<char>(code >= 'a' ? code - 'a' + 'A' : code));
    else if (code == juce::KeyPress::endKey)
        chord.key = Key::End;
    else if (code == '[')
        chord.key = Key::LeftBracket;
    else if (code == ']')
        chord.key = Key::RightBracket;
    else if (code == ',')
        chord.key = Key::Comma;
    else if (code == '.')
        chord.key = Key::Period;
    else if (code == '/')
        chord.key = Key::Slash;
    else
        for (const auto& n : namedCodes())
            if (n.code == code)
                chord.key = n.key;
    if (!chord.valid())
        chord = {};
    return chord;
}

juce::KeyPress keyPressFromChord(const KeyChord& chord)
{
    int flags = 0;
    if (chord.primary)
        flags |= juce::ModifierKeys::commandModifier;
    if (chord.shift)
        flags |= juce::ModifierKeys::shiftModifier;
    if (chord.alt)
        flags |= juce::ModifierKeys::altModifier;
    const int code = codeOf(chord.key);
    const auto text = (chord.key == Key::LeftBracket || chord.key == Key::RightBracket)
                          ? static_cast<juce::juce_wchar>(code)
                          : static_cast<juce::juce_wchar>(0);
    return juce::KeyPress(code, juce::ModifierKeys(flags), text);
}
} // namespace backlinedsp::ui
