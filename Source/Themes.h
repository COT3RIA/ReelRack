#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "BinaryData.h"
#include <map>

// Draws the controls with the PNG themes packed into assets/themes.zip
class ThemeLook : public juce::LookAndFeel_V4
{
public:
    static juce::StringArray names() { return { "Studio hardware", "VHS", "Brutalism", "Aqua glass", "Retro terminal" }; }

    void load (int index)
    {
        struct Info { const char* folder; juce::uint32 text, accent; bool mono; };
        static const Info info[] = { { "hardware",  0xffe9e6df, 0xffe8a33d, true  },
                                     { "vhs",       0xffefe4cf, 0xffd8412f, true  },
                                     { "brutalism", 0xffffffff, 0xffc6f432, false },
                                     { "aqua",      0xffffffff, 0xff4f9cf0, false },
                                     { "terminal",  0xffaef0c6, 0xff5fd38a, true  } };
        const auto& t = info[juce::jlimit (0, 4, index)];
        folder = t.folder;
        text = juce::Colour (t.text);
        accent = juce::Colour (t.accent);
        mono = t.mono;
        images.clear();

        setColour (juce::TextButton::textColourOffId, text);
        setColour (juce::TextButton::textColourOnId, text);
        setColour (juce::ComboBox::textColourId, text);
        setColour (juce::Label::textColourId, text);
        setColour (juce::ToggleButton::textColourId, text);
        setColour (juce::Slider::textBoxTextColourId, text);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff141414));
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
        g.setOpacity (1.0f);
        g.drawImage (image (name), area);
    }

    juce::Font font() const
    {
        return juce::Font (juce::FontOptions (mono ? juce::Font::getDefaultMonospacedFontName()
                                                   : juce::Font::getDefaultSansSerifFontName(), 13.0f, juce::Font::plain));
    }

    juce::Font getTextButtonFont (juce::TextButton&, int) override { return font(); }
    juce::Font getComboBoxFont (juce::ComboBox&) override          { return font(); }
    juce::Font getPopupMenuFont() override                         { return font(); }
    juce::Font getLabelFont (juce::Label&) override                { return font(); }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        const auto area = b.getLocalBounds().toFloat();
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
        g.fillAll (juce::Colour (0xff141414));
        draw (g, "dropdown_menu_bg", { 0.0f, 0.0f, (float) width, (float) height });
    }

    void drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool, bool, bool highlighted, bool ticked,
                            bool, const juce::String& itemText, const juce::String&, const juce::Drawable*, const juce::Colour*) override
    {
        if (highlighted || ticked)
            draw (g, "dropdown_menu_item_hover", area.toFloat().reduced (3.0f, 0.0f));
        g.setColour (text);
        g.setFont (font());
        g.drawText (itemText, area.reduced (12, 0), juce::Justification::centredLeft, true);
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool) override
    {
        const float y = ((float) b.getHeight() - 16.0f) * 0.5f;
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
            draw (g, "input_field", label.getLocalBounds().toFloat());
        LookAndFeel_V4::drawLabel (g, label);
    }

    juce::Colour text, accent;

private:
    juce::String folder;
    bool mono = true;
    std::map<juce::String, juce::Image> images;
};
