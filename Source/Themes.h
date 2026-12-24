#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "BinaryData.h"
#include <map>

// Draws the controls with the PNG themes packed into assets/themes.zip
class ThemeLook : public juce::LookAndFeel_V4
{
public:
    static juce::StringArray names (int language = 0)
    {
        juce::StringArray list;
        if (language == 1)
            for (auto* n : { "Студийный хардвер", "Плёнка / VHS", "Минимал-брутализм", "Матовое стекло Aqua", "Ретро-терминал", "Мягкая студия", "Мягкая студия: тёмная" })
                list.add (juce::String::fromUTF8 (n));
        else
            for (auto* n : { "Studio hardware", "VHS", "Brutalism", "Aqua glass", "Retro terminal", "Soft studio", "Soft studio: dark" })
                list.add (n);
        return list;
    }

    void load (int index)
    {
        struct Info { const char* folder; juce::uint32 text, accent; bool mono; };
        static const Info info[] = { { "hardware",  0xffe9e6df, 0xffe8a33d, true  },
                                     { "vhs",       0xffefe4cf, 0xffd8412f, true  },
                                     { "brutalism", 0xffffffff, 0xffc6f432, false },
                                     { "aqua",      0xffffffff, 0xff4f9cf0, false },
                                     { "terminal",  0xffaef0c6, 0xff5fd38a, true  },
                                     { "soft",      0xff1c1c1e, 0xffff7a12, false },
                                     { "soft",      0xfff2f2f4, 0xffff7a12, false } };
        const auto& t = info[juce::jlimit (0, 6, index)];
        folder = t.folder;
        text = juce::Colour (t.text);
        accent = juce::Colour (t.accent);
        mono = t.mono;
        soft = (index >= 5);
        pal = Palette();
        if (index == 6)
        {
            auto c = [] (juce::uint32 v) { return juce::Colour (v); };
            pal.ctrl = c (0xff2c2c30);        pal.ctrlHover = c (0xff3a3a40);   pal.ctrlDown = c (0xff1f1f22);
            pal.ctrlOff = c (0xff252528);     pal.ctrlOn = c (0xff8a4a14);      pal.popupActive = c (0xff1f1f22);
            pal.border = c (0x22ffffff);      pal.menuBg = c (0xff222225);      pal.menuHi = c (0xff3a3a40);
            pal.checkOn = c (0xfff2f2f4);     pal.checkOff = c (0xff2c2c30);    pal.checkOffHover = c (0xff3a3a40);
            pal.checkBorder = c (0x33ffffff); pal.trackBg = c (0xff48484e);     pal.thumbShadow = c (0x50000000);
            pal.thumb = c (0xffe8e8ea);       pal.thumbDown = c (0xffbdbdc2);   pal.panelTop = c (0xf22a2a2e);
            pal.panelBottom = c (0xf2181819); pal.panelEdge = c (0x28ffffff);   pal.recFill = c (0xff0c0c0d);
        }
        images.clear();

        setColour (juce::TextButton::textColourOffId, text);
        setColour (juce::TextButton::textColourOnId, text);
        setColour (juce::ComboBox::textColourId, text);
        setColour (juce::Label::textColourId, text);
        setColour (juce::ToggleButton::textColourId, text);
        setColour (juce::Slider::textBoxTextColourId, text);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        // slightly transparent: an opaque colour makes JUCE paint the square corners of the rounded menu
        setColour (juce::PopupMenu::backgroundColourId, soft ? pal.menuBg.withAlpha (0.99f) : juce::Colour (0xff141414));
    }

    juce::Image image (const juce::String& name)
    {
        auto found = images.find (name);
        if (found != images.end()) return found->second;

        juce::Image result;
        juce::ZipFile zip (new juce::MemoryInputStream (BinaryData::themes_zip, (size_t) BinaryData::themes_zipSize, false), true);
        const int index = zip.getIndexOfFileName (folder + "/" + name + ".png");
        if (index >= 0)
        {
            std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (index));
            juce::MemoryBlock block;
            if (stream != nullptr)
            {
                stream->readIntoMemoryBlock (block);
                result = juce::ImageFileFormat::loadFrom (block.getData(), block.getSize());
            }
        }
        images[name] = result;
        return result;
    }

    void draw (juce::Graphics& g, const juce::String& name, juce::Rectangle<float> area)
    {
        if (soft) return;
        g.setOpacity (1.0f);
        g.drawImage (image (name), area);
    }

    juce::Font font() const
    {
        return juce::Font (juce::FontOptions (mono ? juce::Font::getDefaultMonospacedFontName()
                                                   : juce::Font::getDefaultSansSerifFontName(), 13.0f,
                                      soft ? juce::Font::bold : juce::Font::plain));
    }

    juce::Font getTextButtonFont (juce::TextButton&, int) override { return font(); }
    juce::Font getComboBoxFont (juce::ComboBox&) override          { return font(); }
    juce::Font getPopupMenuFont() override                         { return font(); }

    // no system drop shadow: Windows draws it around the square window and it shows in the corners of the rounded menu
    int getMenuWindowFlags() override { return soft ? 0 : juce::LookAndFeel_V4::getMenuWindowFlags(); }
    juce::Font getLabelFont (juce::Label&) override                { return font(); }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        const auto area = b.getLocalBounds().toFloat();
        const bool toggledOn = b.getToggleState() && b.getName() != "record"; // pin button
        down = down || toggledOn;
        if (soft)
        {
            if (b.getName() == "record")
            {
                if (b.getToggleState())
                    g.setColour (pal.recFill);
                else
                    g.setGradientFill (juce::ColourGradient (juce::Colour (down ? 0xffff9a40 : over ? 0xffffc283 : 0xffffb066), 0.0f, area.getY(),
                                                             juce::Colour (0xffff6a00), 0.0f, area.getBottom(), false));
                g.fillRoundedRectangle (area, 12.0f);
                return;
            }
            g.setColour (! b.isEnabled() ? pal.ctrlOff : toggledOn ? pal.ctrlOn : down ? pal.ctrlDown : over ? pal.ctrlHover : pal.ctrl);
            g.fillRoundedRectangle (area, 10.0f);
            g.setColour (pal.border);
            g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.0f);
            return;
        }
        if (b.getName() == "record")
        {
            draw (g, juce::String ("button_record_") + (b.getToggleState() ? "recording" : down ? "pressed" : over ? "hover" : "normal"), area);
            draw (g, "rec_dot_on", { area.getCentreX() - 50.0f, area.getCentreY() - 7.0f, 14.0f, 14.0f });
            return;
        }
        const juce::String size = b.getWidth() >= 300 ? "wide" : b.getWidth() >= 140 ? "half" : "small";
        draw (g, "button_" + size + "_" + (! b.isEnabled() ? "disabled" : down ? "pressed" : over ? "hover" : "normal"), area);
    }

    void drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box) override
    {
        if (soft)
        {
            const juce::Rectangle<float> area (0.0f, 0.0f, (float) width, (float) height);
            g.setColour (box.isPopupActive() ? pal.popupActive : box.isMouseOver (true) ? pal.ctrlHover : pal.ctrl);
            g.fillRoundedRectangle (area, 10.0f);
            g.setColour (pal.border);
            g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.0f);
            juce::Path arrow;
            arrow.addTriangle ((float) width - 22.0f, (float) height * 0.5f - 3.0f, (float) width - 12.0f, (float) height * 0.5f - 3.0f,
                               (float) width - 17.0f, (float) height * 0.5f + 3.5f);
            g.setColour (text);
            g.fillPath (arrow);
            return;
        }
        const juce::String size = width >= 300 ? "wide" : "mid";
        draw (g, "dropdown_" + size + "_" + (box.isPopupActive() ? "open" : box.isMouseOver (true) ? "hover" : "normal"),
              { 0.0f, 0.0f, (float) width, (float) height });
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (6, 1, box.getWidth() - 36, box.getHeight() - 2);
        label.setFont (font());
    }

    void drawPopupMenuBackground (juce::Graphics& g, int width, int height) override
    {
        if (soft)
        {
            const juce::Rectangle<float> area (0.0f, 0.0f, (float) width, (float) height);
            g.setColour (pal.menuBg);
            g.fillRoundedRectangle (area, 10.0f);
            g.setColour (pal.border);
            g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.0f);
            return;
        }
        g.fillAll (juce::Colour (0xff141414));
        draw (g, "dropdown_menu_bg", { 0.0f, 0.0f, (float) width, (float) height });
    }

    void drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool, bool enabled, bool highlighted, bool ticked,
                            bool, const juce::String& itemText, const juce::String&, const juce::Drawable*, const juce::Colour*) override
    {
        if (soft && (highlighted || ticked))
        {
            g.setColour (pal.menuHi);
            g.fillRoundedRectangle (area.toFloat().reduced (3.0f, 1.0f), 6.0f);
        }
        else if (highlighted || ticked)
            draw (g, "dropdown_menu_item_hover", area.toFloat().reduced (3.0f, 0.0f));
        g.setColour (text.withMultipliedAlpha (enabled ? 1.0f : 0.45f));
        g.setFont (font());
        g.drawText (itemText, area.reduced (12, 0), juce::Justification::centredLeft, true);
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool) override
    {
        const float y = ((float) b.getHeight() - 16.0f) * 0.5f;
        if (soft)
        {
            const juce::Rectangle<float> box (0.0f, y, 16.0f, 16.0f);
            g.setColour (b.getToggleState() ? pal.checkOn : over ? pal.checkOffHover : pal.checkOff);
            g.fillRoundedRectangle (box, 5.0f);
            g.setColour (pal.checkBorder);
            g.drawRoundedRectangle (box.reduced (0.5f), 5.0f, 1.0f);
            if (b.getToggleState())
            {
                juce::Path tick;
                tick.startNewSubPath (3.5f, y + 8.5f);
                tick.lineTo (6.5f, y + 11.5f);
                tick.lineTo (12.5f, y + 4.5f);
                g.setColour (accent);
                g.strokePath (tick, juce::PathStrokeType (2.2f));
            }
        }
        else
        draw (g, juce::String (b.getToggleState() ? "checkbox_on" : "checkbox_off") + (over ? "_hover" : ""), { 0.0f, y, 16.0f, 16.0f });
        g.setColour (text);
        g.setFont (font());
        g.drawText (b.getButtonText(), b.getLocalBounds().withTrimmedLeft (24), juce::Justification::centredLeft, true);
    }

    int getSliderThumbRadius (juce::Slider&) override { return 6; }

    void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float pos, float, float,
                           juce::Slider::SliderStyle, juce::Slider& slider) override
    {
        const float centre = (float) y + (float) height * 0.5f;
        if (soft)
        {
            const juce::Rectangle<float> bar ((float) x, centre - 3.0f, (float) width, 6.0f);
            g.setColour (pal.trackBg);
            g.fillRoundedRectangle (bar, 3.0f);
            g.setColour (accent);
            g.fillRoundedRectangle (bar.withRight (pos), 3.0f);
            g.setColour (pal.thumbShadow);
            g.fillEllipse (pos - 8.0f, centre - 7.0f, 16.0f, 16.0f);
            g.setColour (slider.isMouseButtonDown() ? pal.thumbDown : pal.thumb);
            g.fillEllipse (pos - 8.0f, centre - 8.0f, 16.0f, 16.0f);
            return;
        }
        const juce::Rectangle<float> track ((float) x - 6.0f, centre - 3.0f, (float) width + 12.0f, 6.0f);
        draw (g, "slider_track", track);
        {
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (track.withRight (pos).toNearestInt());
            draw (g, "slider_fill", track);
        }
        draw (g, slider.isMouseButtonDown() ? "slider_thumb_pressed" : slider.isMouseOver() ? "slider_thumb_hover" : "slider_thumb_normal",
              { pos - 6.0f, centre - 9.0f, 12.0f, 18.0f });
    }

    void drawLabel (juce::Graphics& g, juce::Label& label) override
    {
        if (dynamic_cast<juce::Slider*> (label.getParentComponent()) != nullptr)
        {
            if (soft)
            {
                g.setColour (pal.ctrl);
                g.fillRoundedRectangle (label.getLocalBounds().toFloat(), 8.0f);
            }
            else
                draw (g, "input_field", label.getLocalBounds().toFloat());
        }
        LookAndFeel_V4::drawLabel (g, label);
    }

    void drawPanel (juce::Graphics& g, juce::Rectangle<float> area)
    {
        if (! soft) { draw (g, "window_panel", area); return; }
        g.setGradientFill (juce::ColourGradient (pal.panelTop, 0.0f, area.getY(),
                                                 pal.panelBottom, 0.0f, area.getBottom(), false));
        g.fillRoundedRectangle (area, 20.0f);
        g.setColour (pal.panelEdge);
        g.drawRoundedRectangle (area.reduced (0.5f), 20.0f, 1.0f);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool over, bool down) override
    {
        if (b.getName() == "recordingFolders")
        {
            juce::Path icon;
            icon.startNewSubPath (2, 17);
            icon.lineTo (2, 5);
            icon.quadraticTo (2, 3, 4, 3);
            icon.lineTo (9, 3);
            icon.lineTo (12, 6);
            icon.lineTo (19, 6);
            icon.quadraticTo (21, 6, 21, 8);
            icon.lineTo (21, 10);
            icon.startNewSubPath (2, 17);
            icon.lineTo (5, 10);
            icon.lineTo (23, 10);
            icon.lineTo (20, 18);
            icon.quadraticTo (19.5f, 19, 18, 19);
            icon.lineTo (4, 19);
            icon.quadraticTo (2, 19, 2, 17);
            icon.closeSubPath();
            g.setColour (text);
            g.strokePath (icon, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                          juce::AffineTransform::translation (b.getWidth() * 0.5f - 12.5f, b.getHeight() * 0.5f - (down ? 10.0f : 11.0f)));
            return;
        }
        if (! soft) { LookAndFeel_V4::drawButtonText (g, b, over, down); return; }
        const bool recording = b.getName() == "record" && b.getToggleState();
        g.setColour ((recording ? accent : text).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.4f));
        g.setFont (font());
        g.drawText (b.getName() == "record" ? b.getButtonText().toUpperCase() : b.getButtonText(), b.getLocalBounds(), juce::Justification::centred, true);
    }

    juce::Colour text, accent;

private:
    juce::String folder;
    struct Palette
    {
        juce::Colour ctrl { 0xffe6e6e8 }, ctrlHover { 0xfff2f2f4 }, ctrlDown { 0xffd2d2d6 }, ctrlOff { 0xffe0e0e2 }, ctrlOn { 0xffffc283 },
                     popupActive { 0xffd8d8dc }, border { 0x14000000 }, menuBg { 0xfff0f0f2 }, menuHi { 0xffdcdce0 },
                     checkOn { 0xff1c1c1e }, checkOff { 0xffe6e6e8 }, checkOffHover { 0xfff6f6f8 }, checkBorder { 0x22000000 },
                     trackBg { 0xffc6c6ca }, thumbShadow { 0x30000000 }, thumb { 0xffffffff }, thumbDown { 0xffe2e2e6 },
                     panelTop { 0xf2dcdcde }, panelBottom { 0xf2c9c9cc }, panelEdge { 0x40ffffff }, recFill { 0xff1c1c1e };
    };
    Palette pal;
    bool mono = true, soft = false;
    std::map<juce::String, juce::Image> images;
};
