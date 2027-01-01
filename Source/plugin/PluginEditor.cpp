#include "PluginEditor.h"

namespace
{
const juce::Colour caseColour { 0xff1b1c1f }, panelColour { 0xff26282c }, lineColour { 0xff3c3f45 }, inkColour { 0xffe9e4d6 }, dimColour { 0xffa19d92 };
constexpr int keyPanelWidth = 250;
constexpr int headerHeight = 48, scopeHeight = 58, columnsTop = headerHeight + scopeHeight, rowHeight = 76, footerHeight = 70;
constexpr int columnTitle = 24, labelHeight = 14, knobHeight = 56, menuHeight = 32, triggerHeight = 62, editHeight = 28, soundBarHeight = 38;

juce::Font font (float size, bool bold = false) { return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain)); }

// Shows its value underneath, or only in the tooltip and beside the knob while dragging.
class Knob : public juce::Slider
{
public:
    Knob (const ParamDef& d, bool valueBelow) : Slider (RotaryHorizontalVerticalDrag, NoTextBox), name (d.name), tip (d.tip)
    {
        if (! valueBelow) return;
        setColour (textBoxTextColourId, inkColour);
        setColour (textBoxOutlineColourId, juce::Colours::transparentBlack);
        setTextBoxStyle (TextBoxBelow, false, 76, 14);
    }
    juce::String getTooltip() override { return name + ": " + getTextFromValue (getValue()) + (tip.isEmpty() ? juce::String() : "\n" + tip); }
    void parentHierarchyChanged() override
    {
        Slider::parentHierarchyChanged();
        if (getTextBoxPosition() != NoTextBox) return;
        if (auto* editor = findParentComponentOfClass<juce::AudioProcessorEditor>()) setPopupDisplayEnabled (true, false, editor);
    }
private:
    const juce::String name, tip;
};

// One parameter: a knob, switch or menu, whichever suits it.
class Control : public juce::Component, private juce::Timer
{
public:
    Control (juce::AudioProcessorValueTreeState& s, const ParamDef& d, juce::Colour accent, bool showLabel = true, bool showValue = false) : weight (d.kind == ParamDef::choice ? 1.45f : 1.0f)
    {
        auto& parameter = *s.getParameter (d.id);
        if (d.kind != ParamDef::toggle && showLabel)
        {
            label.setText (d.label, juce::dontSendNotification);
            label.setJustificationType (juce::Justification::centred);
            label.setFont (font (12.0f));
            label.setColour (juce::Label::textColourId, dimColour);
            label.setMinimumHorizontalScale (0.8f);
            label.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (label);
        }
        if (d.kind == ParamDef::toggle)
        {
            auto b = std::make_unique<juce::TextButton> (d.label);
            b->setClickingTogglesState (true);
            b->setColour (juce::TextButton::buttonOnColourId, accent);
            buttonAttachment = std::make_unique<juce::ButtonParameterAttachment> (parameter, *b);
            b->setTooltip (d.tip);
            widget = std::move (b);
        }
        else if (d.kind == ParamDef::choice)
        {
            auto b = std::make_unique<juce::ComboBox>();
            b->addItemList (d.choices, 1);
            b->setTooltip (d.tip);
            boxAttachment = std::make_unique<juce::ComboBoxParameterAttachment> (parameter, *b);
            widget = std::move (b);
        }
        else
        {
            auto k = std::make_unique<Knob> (d, showValue);
            k->setColour (juce::Slider::rotarySliderFillColourId, accent);
            sliderAttachment = std::make_unique<juce::SliderParameterAttachment> (parameter, *k);
            k->setDoubleClickReturnValue (true, d.initial);
            widget = std::move (k);
        }
        widget->setTitle (d.name);
        addAndMakeVisible (*widget);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        if (buttonAttachment != nullptr) { widget->setBounds (r.withSizeKeepingCentre (getWidth() - 6, 26)); return; }
        if (label.isVisible()) label.setBounds (r.removeFromTop (labelHeight));
        widget->setBounds (boxAttachment != nullptr ? r.withSizeKeepingCentre (getWidth() - 6, 26) : r);
    }

    // Marks where modulation has taken the knob.
    void follow (std::function<std::optional<float>()> f)
    {
        live = std::move (f);
        timerCallback();
        startTimerHz (30);
    }

    // Greys out the items of a menu that mean nothing at the moment.
    void allow (const std::function<bool (int)>& allowed)
    {
        if (auto* box = dynamic_cast<juce::ComboBox*> (widget.get()))
            for (int i = 0; i < box->getNumItems(); ++i) if (const bool ok = allowed (i); ok != box->isItemEnabled (i + 1)) box->setItemEnabled (i + 1, ok);
    }

    const float weight;

private:
    void timerCallback() override
    {
        auto* k = dynamic_cast<juce::Slider*> (widget.get());
        if (k == nullptr) return;
        const auto now = live();
        const juce::var mark = now ? juce::var (k->valueToProportionOfLength (juce::jlimit (k->getMinimum(), k->getMaximum(), (double) *now))) : juce::var();
        if (k->getProperties()["live"] == mark) return;
        k->getProperties().set ("live", mark);
        k->repaint();
    }

    std::function<std::optional<float>()> live;
    juce::Label label;
    std::unique_ptr<juce::Component> widget;            // outlives the attachments below
    std::unique_ptr<juce::SliderParameterAttachment> sliderAttachment;
    std::unique_ptr<juce::ButtonParameterAttachment> buttonAttachment;
    std::unique_ptr<juce::ComboBoxParameterAttachment> boxAttachment;
};

// The shape of an envelope over time, redrawn as its controls or their automation move.
class Graph : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    Graph (PsrProcessor& p, const EnvelopeGraph& g, const juce::String& title, juce::Colour c) : psr (p), source (g), colour (c), title_ (title)
    {
        setTitle (title + " graph");
        timerCallback();
        startTimerHz (30);
    }
    float seconds() const { return span; }
    const EnvelopeView& shown() const { return view; }

    void paint (juce::Graphics& g) override
    {
        const auto box = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (caseColour);
        g.fillRoundedRectangle (box, 3.0f);
        const auto area = box.reduced (4.0f, 4.0f).withTrimmedBottom (9.0f);
        const bool flipped = view.amount < 0.0f, dim = view.amount == 0.0f;
        const auto place = [&] (float t, float level) { return juce::Point<float> (area.getX() + area.getWidth() * juce::jmin (1.0f, t / span), flipped ? area.getY() + area.getHeight() * level : area.getBottom() - area.getHeight() * level); };

        juce::Path line;
        line.startNewSubPath (place (0, 0));
        for (auto& p : view.curve.points)
        {
            if (p.seconds > span) { line.lineTo (place (span, view.curve.at (span))); break; }
            line.lineTo (place (p.seconds, p.level));
        }
        auto fill = line;
        fill.lineTo (place (juce::jmin (span, view.curve.end()), 0));
        fill.closeSubPath();
        g.setColour (colour.withAlpha (dim ? 0.07f : 0.22f));
        g.fillPath (fill);
        if (view.curve.keyUp >= 0.0f && view.curve.keyUp < span)
        {
            const float x = place (view.curve.keyUp, 0).x, dashes[] { 2.0f, 2.0f };
            g.setColour (dimColour.withAlpha (0.6f));
            g.drawDashedLine ({ x, area.getY(), x, area.getBottom() }, dashes, 2, 1.0f);
        }
        g.setColour (colour.withAlpha (dim ? 0.35f : 1.0f));
        g.strokePath (line, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved));
        if (view.dot && ! dim)
        {
            const auto at = place (view.dot->seconds, view.dot->level);
            g.setColour (inkColour.withAlpha (0.25f));
            g.drawVerticalLine (juce::roundToInt (at.x), area.getY(), area.getBottom());
            g.setColour (inkColour);
            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (at));
        }
        g.setColour (dimColour);
        g.setFont (font (9.0f));
        const auto footer = box.reduced (4.0f, 0.0f).withTop (area.getBottom());
        g.drawText (span < 0.999f ? juce::String (juce::roundToInt (span * 1000.0f)) + " ms" : juce::String (std::round (span * 10.0f) / 10.0f) + " s", footer, juce::Justification::centredRight);
        if (dim) g.drawText (view.why.isEmpty() ? "no effect" : view.why, footer, juce::Justification::centredLeft);
        else if (view.note.isNotEmpty()) g.drawText (view.note, footer, juce::Justification::centredLeft);
    }

private:
    void timerCallback() override
    {
        auto now = source ([this] (const juce::String& id) { auto* v = psr.state.getRawParameterValue (id); jassert (v != nullptr); return v != nullptr ? v->load() : 0.0f; });
        const auto same = [] (const psr::EnvelopeCurve& a, const psr::EnvelopeCurve& b)
        { return a.keyUp == b.keyUp && std::equal (a.points.begin(), a.points.end(), b.points.begin(), b.points.end(), [] (auto& p, auto& q) { return p.seconds == q.seconds && p.level == q.level; }); };
        if (span > 0.0f && now.amount == view.amount && now.why == view.why && now.note == view.note && same (now.curve, view.curve))
        {
            const bool still = now.dot.has_value() == view.dot.has_value() && (! now.dot || (now.dot->seconds == view.dot->seconds && now.dot->level == view.dot->level));
            view.dot = now.dot;
            if (! still && view.amount != 0.0f) repaint();
            return;
        }
        view = std::move (now);
        span = 0.01f;                                           // round lengths, so that the scale holds still while a knob turns
        for (float decade = 0.01f; span < view.curve.end() * 0.999f; decade *= 10.0f)
            for (float step : { 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 5.0f, 7.0f, 10.0f }) if ((span = decade * step) >= view.curve.end() * 0.999f) break;
        setTooltip ((colour == juce::Colour (0xffb38ad6) ? "Where the LFO takes its target: the bottom is the least it can be, the top the most. The dot is where it is now" : view.dot || title_.containsIgnoreCase ("mix") ? "The envelope over time. The dot follows the newest note" : "The envelope over time") + juce::String (view.curve.keyUp >= 0.0f ? "; the dashed line is where the key is let go" : "")
                    + (view.note.contains ("cut off") ? ".\nFlat where the knob runs out of range: turn on One Way, move the knob towards the middle or turn Amount down" : "")
                    + (view.amount == 0.0f ? ".\nDimmed because it has no effect: " + view.why : view.amount < 0.0f ? ".\nUpside down because Env Amt is negative" : ""));
        repaint();
    }

    PsrProcessor& psr;
    const EnvelopeGraph source;
    const juce::Colour colour;
    const juce::String title_;
    EnvelopeView view;
    float span = 0.0f;
};

// The plugin's output: its waveform, its spectrum and its peak level.
class Scope : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    Scope (const OutputTap& t, juce::Colour c) : tap (t), colour (c)
    {
        setTitle ("Output display");
        setTooltip ("What the plugin is putting out. Left: the waveform, enlarged to fit. Right: the spectrum from 30 Hz to 20 kHz, where aliasing shows up as extra peaks between the harmonics");
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        auto all = getLocalBounds().toFloat().reduced (2.0f);
        auto meter = all.removeFromRight (64.0f);
        const auto waveBox = all.removeFromLeft (all.getWidth() * 0.45f).withTrimmedRight (2.0f), box = all.withTrimmedLeft (2.0f);
        g.setColour (juce::Colour (0xff141517));
        for (auto& b : { waveBox, box }) g.fillRoundedRectangle (b, 4.0f);

        const auto area = waveBox.reduced (4.0f);
        g.setColour (lineColour);
        g.drawHorizontalLine (juce::roundToInt (area.getCentreY()), area.getX(), area.getRight());
        if (now.peak > silent)
        {
            juce::Path line;
            const float gain = area.getHeight() * 0.48f / now.peak;
            const size_t count = now.wave.size();
            for (size_t i = 0; i < count; ++i)
            {
                const juce::Point<float> at (area.getX() + area.getWidth() * (float) i / (float) (count - 1), area.getCentreY() - gain * now.wave[i]);
                if (i == 0) line.startNewSubPath (at); else line.lineTo (at);
            }
            g.setColour (colour);
            g.strokePath (line, juce::PathStrokeType (1.4f));
        }

        const auto bars = box.reduced (4.0f);
        const auto x = [&] (float band) { return bars.getX() + bars.getWidth() * band / (float) (OutputAnalysis::bands - 1); };
        g.setFont (font (9.0f));
        for (auto [hz, name] : { std::pair { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
        {
            const float at = x ((float) (OutputAnalysis::bands - 1) * std::log (hz / OutputAnalysis::lowest) / std::log (OutputAnalysis::highest / OutputAnalysis::lowest));
            g.setColour (lineColour);
            g.drawVerticalLine (juce::roundToInt (at), bars.getY(), bars.getBottom());
            g.setColour (dimColour);
            g.drawText (name, juce::Rectangle<float> (at + 3.0f, bars.getY() - 2.0f, 30.0f, 10.0f), juce::Justification::left);
        }
        juce::Path top;
        for (int b = 0; b < OutputAnalysis::bands; ++b)
        {
            const juce::Point<float> at (x ((float) b), bars.getBottom() - bars.getHeight() * juce::jlimit (0.0f, 1.0f, 1.0f - now.spectrum[(size_t) b] / OutputAnalysis::floorDb));
            if (b == 0) top.startNewSubPath (at); else top.lineTo (at);
        }
        auto fill = top;
        fill.lineTo (bars.getBottomRight());
        fill.lineTo (bars.getBottomLeft());
        fill.closeSubPath();
        g.setColour (colour.withAlpha (0.25f));
        g.fillPath (fill);
        g.setColour (colour);
        g.strokePath (top, juce::PathStrokeType (1.2f));

        meter.removeFromLeft (6.0f);
        const float db = juce::Decibels::gainToDecibels (held, -60.0f);
        g.setColour (dimColour);
        g.setFont (font (11.0f));
        g.drawText ("Peak", meter.removeFromTop (16.0f), juce::Justification::centred);
        g.setColour (held > 0.8f ? juce::Colour (0xffe8a33d) : inkColour);                  // where the soft limiter starts
        g.setFont (font (12.0f, true));
        g.drawText (db <= -60.0f ? juce::String ("-") : juce::String (db, 1) + " dB", meter.removeFromTop (18.0f), juce::Justification::centred);
        const auto bar = meter.withTrimmedTop (4.0f).withHeight (6.0f);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (1.0f + db / 60.0f)), 2.0f);
        g.setColour (lineColour);
        g.drawRoundedRectangle (bar, 2.0f, 1.0f);
    }

private:
    static constexpr float silent = 0.0003f;
    void timerCallback() override
    {
        const auto at = tap.position();
        std::array<float, OutputAnalysis::length> x {};
        missed = at == seen ? missed + 1 : 0;
        if (missed > 0 && missed < 10) return;                  // between two of the host's blocks. Longer than that, it has stopped
        if (missed == 0) tap.latest (x.data(), (int) x.size());
        seen = at;
        float loudest = 0.0f;
        for (float v : x) loudest = juce::jmax (loudest, std::abs (v));
        if (loudest <= silent && idle) return;
        now.update (x.data(), tap.rate);
        held = juce::jmax (now.peak, held * 0.93f);
        idle = loudest <= silent && held < 0.001f && *std::max_element (now.spectrum.begin(), now.spectrum.end()) <= OutputAnalysis::floorDb;
        if (idle) held = 0.0f;
        repaint();
    }

    const OutputTap& tap;
    const juce::Colour colour;
    OutputAnalysis now;
    juce::uint32 seen = 0;
    int missed = 0;
    float held = 0.0f;
    bool idle = true;
};

// A titled strip of controls, and the graph of their envelope if they have one.
class Panel : public juce::Component, private juce::Timer
{
public:
    Panel (PsrProcessor& p, const PanelSpec& spec) : title (spec.title), accent (spec.colour), ids (spec.ids), shows (spec.shows), allows (spec.allows), value ([&p] (const juce::String& id) { return p.state.getRawParameterValue (id)->load(); })
    {
        for (auto& id : spec.ids)
        {
            const int index = p.instrument->indexOf (id);
            jassert (index >= 0);
            auto* c = controls.add (new Control (p.state, p.instrument->params[(size_t) index], accent));
            addAndMakeVisible (c);
            weight += c->weight;
            if (p.instrument->canMove (id)) c->follow ([this, &p, id] { return p.instrument->live (id, value); });
        }
        if (spec.lfo >= 0)
        {
            remove.setTitle ("Remove " + spec.title);
            remove.setTooltip ("Remove " + spec.title);
            remove.onClick = [&p, n = spec.lfo] { p.removeLfo (n); };       // the editor notices, and takes this panel away
            addAndMakeVisible (remove);
        }
        if (shows)                                              // room for the longest set of controls
        {
            weight = 0.0f;
            for (int choice = 0; choice < 8; ++choice)
            {
                float sum = 0.0f;
                for (int i = 0; i < ids.size(); ++i) if (shows (ids[i], [choice] (const juce::String&) { return (float) choice; })) sum += controls[i]->weight;
                weight = juce::jmax (weight, sum);
            }
            timerCallback();
            startTimerHz (15);
        }
        if (! spec.graph) return;
        graph = std::make_unique<Graph> (p, spec.graph, spec.title, accent);
        addAndMakeVisible (*graph);
        weight += graphWeight;
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (panelColour);
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), 5.0f);
        g.setColour (accent);
        g.setFont (font (12.0f, true));
        g.drawText (title, 10, 4, getWidth() - 20, 15, juce::Justification::left);
    }

    void resized() override
    {
        remove.setBounds (66, 4, 22, 15);
        const auto area = getLocalBounds().reduced (6, 4).withTrimmedTop (14).toFloat();
        float x = area.getX();
        for (auto* c : controls)
        {
            if (! c->isVisible()) continue;
            const float w = area.getWidth() * c->weight / weight;
            c->setBounds (juce::Rectangle<float> (x, area.getY(), w, area.getHeight()).toNearestInt());
            x += w;
        }
        if (graph != nullptr) graph->setBounds (juce::Rectangle<float> (x, area.getY(), area.getRight() - x, area.getHeight()).toNearestInt().withTrimmedTop (-10).reduced (2, 0));
    }

    float weight = 0.0f;

private:
    void timerCallback() override
    {
        bool changed = false;
        for (int i = 0; i < ids.size(); ++i)
            if (const bool show = shows (ids[i], value); show != controls[i]->isVisible()) { controls[i]->setVisible (show); changed = true; }
        if (changed) resized();
        if (allows) for (int i = 0; i < ids.size(); ++i) controls[i]->allow ([&] (int item) { return allows (ids[i], item, value); });
    }

    juce::String title;
    juce::Colour accent;
    const juce::StringArray ids;
    const std::function<bool (const juce::String&, const ValueOf&)> shows;
    const std::function<bool (const juce::String&, int, const ValueOf&)> allows;
    const ValueOf value;
    static constexpr float graphWeight = 2.2f;
    juce::OwnedArray<Control> controls;
    std::unique_ptr<Graph> graph;
    juce::TextButton remove { "x" };
};

// Above the LFOs that can be added: a button to fold each one's controls away, and one for another.
class LfoBar : public juce::Component
{
public:
    static constexpr int height = 28;
    explicit LfoBar (PsrProcessor& p)
    {
        for (int n = 0; n < Instrument::moreLfos; ++n)
        {
            if (! p.hasLfo (n)) continue;
            const auto name = "LFO " + juce::String (n + 2);
            auto* b = buttons.add (new juce::TextButton (name));
            b->setTooltip ("Show or hide " + name + ". It keeps working while hidden");
            b->setTitle ("Show " + name);
            b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb38ad6));
            b->setToggleState ((p.openLfos >> n) & 1, juce::dontSendNotification);
            b->onClick = [&p, n] { p.openLfos ^= 1 << n; };
        }
        auto* more = buttons.add (new juce::TextButton ("+ Add LFO"));
        more->setTitle ("Add LFO");
        more->setTooltip ("Add another LFO. There is room for " + juce::String (p.instrument->lfoCount + 1) + " in all, and any of them can move another one's Rate or Amount");
        more->setEnabled (buttons.size() <= p.instrument->lfoCount);
        more->onClick = [&p] { p.addLfo(); };
        for (auto* b : buttons) addAndMakeVisible (b);
    }
    void resized() override { for (int i = 0; i < buttons.size(); ++i) buttons[i]->setBounds (2 + i * 72, 2, i == buttons.size() - 1 ? 90 : 68, height - 4); }
private:
    juce::OwnedArray<juce::TextButton> buttons;
};

// One pad of the designer: number and note, with the name of the sound it holds.
class PadButton : public juce::Button
{
public:
    explicit PadButton (juce::Colour c) : Button ({}), accent (c) { setTriggeredOnMouseDown (true); }
    void show (const juce::String& newTop, const juce::String& newName, bool selected)
    {
        setToggleState (selected, juce::dontSendNotification);
        if (newTop == top && newName == name) return;
        top = newTop;
        name = newName;
        setTitle (top + ", " + name);
        repaint();
    }
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto c = getToggleState() ? accent : juce::Colour (0xff4a4d54);
        if (down) c = c.darker (0.25f); else if (over) c = c.brighter (0.12f);
        auto r = getLocalBounds().reduced (3);
        g.setColour (c);
        g.fillRoundedRectangle (r.toFloat(), 5.0f);
        if (hasKeyboardFocus (false)) { g.setColour (inkColour); g.drawRoundedRectangle (r.toFloat(), 5.0f, 1.5f); }
        r.reduce (5, 4);
        g.setColour (getToggleState() ? caseColour : dimColour);
        g.setFont (font (11.0f));
        g.drawText (top, r.removeFromTop (13), juce::Justification::left);
        g.setColour (getToggleState() ? caseColour : inkColour);
        g.setFont (font (13.0f, true));
        g.drawFittedText (name, r, juce::Justification::centredLeft, 2, 0.85f);
    }
private:
    juce::Colour accent;
    juce::String top, name;
};

// The stacks' rows, shared by all columns so they line up. A label that several columns have in
// common goes in the key at the left; a control keeps its own only where it differs.
struct StackRows
{
    struct Row { juce::String key; int height = menuHeight; };
    std::vector<Row> rows;
    bool hasKey = false;

    static juce::String labelOf (const Instrument& instrument, const juce::String& id)
    {
        if (id == "decay") return "Decay";
        const int index = instrument.indexOf (id);
        return index < 0 || instrument.params[(size_t) index].kind == ParamDef::toggle ? juce::String() : instrument.params[(size_t) index].label;
    }

    explicit StackRows (const Instrument& instrument)
    {
        size_t count = 0;
        for (auto& c : instrument.columns) count = juce::jmax (count, (size_t) c.main.size());
        rows.resize (count);
        for (size_t i = 0; i < count; ++i)
        {
            juce::StringArray labels;
            for (auto& c : instrument.columns) if (const auto l = labelOf (instrument, c.main[(int) i]); l.isNotEmpty()) labels.add (l);
            int best = 1;
            for (auto& l : labels)
            {
                int same = 0;
                for (auto& other : labels) same += other == l;
                if (same > best) { best = same; rows[i].key = l; }
            }
        }
        hasKey = std::count_if (rows.begin(), rows.end(), [] (auto& row) { return row.key.isNotEmpty(); }) >= 2;
        for (size_t i = 0; i < count; ++i)
        {
            if (! hasKey) rows[i].key = {};
            int body = menuHeight, extra = 0;
            for (auto& c : instrument.columns)
            {
                const auto id = c.main[(int) i];
                const int index = instrument.indexOf (id);
                if (id == "decay" || (index >= 0 && instrument.params[(size_t) index].kind != ParamDef::choice && instrument.params[(size_t) index].kind != ParamDef::toggle)) body = knobHeight;
                if (needsLabel (instrument, id, i)) extra = labelHeight;
            }
            rows[i].height = body + extra;
        }
    }
    bool needsLabel (const Instrument& instrument, const juce::String& id, size_t row) const
    {
        const auto l = labelOf (instrument, id);
        return l.isNotEmpty() && l != rows[row].key;
    }
};

class KeyColumn : public juce::Component
{
public:
    static constexpr int width = 62;
    explicit KeyColumn (const StackRows& r) : stack (r) { setInterceptsMouseClicks (false, false); }
    void paint (juce::Graphics& g) override
    {
        g.setColour (dimColour);
        g.setFont (font (13.0f, true));
        int y = columnTitle;
        for (auto& row : stack.rows)
        {
            // level with the knobs, which sit at the bottom of a taller row
            const int body = row.height >= knobHeight ? knobHeight : menuHeight;
            g.drawText (row.key, 0, y + row.height - body, width - 8, body == knobHeight ? knobHeight - 16 : body, juce::Justification::centredRight);
            y += row.height;
        }
    }
private:
    const StackRows stack;
};

// How the chosen algorithm connects the operators: modulators above what they feed, the ones you hear at the bottom.
class AlgorithmDiagram : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit AlgorithmDiagram (juce::Colour c) : accent (c)
    {
        setTitle ("Algorithm diagram");
        setTooltip ("How the operators are connected. An arrow means the upper one modulates the lower one. Coloured ones are heard; the filled one is the main carrier. The loop on 1 is Feedback");
    }
    void show (int newAlgorithm, bool newFeedback, const std::array<ColumnSpec::Role, 4>& newRoles)
    {
        if (newAlgorithm == algorithm && newFeedback == feedback && newRoles == roles) return;
        algorithm = newAlgorithm; feedback = newFeedback; roles = newRoles;
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        struct Place { float x; int row; };                     // row 3 is the bottom one
        static constexpr Place places[8][4] = { { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 0, 3 } },             { { -0.6f, 1 }, { 0.6f, 1 }, { 0, 2 }, { 0, 3 } },
                                                { { -0.6f, 2 }, { 0.6f, 1 }, { 0.6f, 2 }, { 0, 3 } },   { { -0.6f, 1 }, { -0.6f, 2 }, { 0.6f, 2 }, { 0, 3 } },
                                                { { -0.6f, 2 }, { -0.6f, 3 }, { 0.6f, 2 }, { 0.6f, 3 } }, { { 0, 2 }, { -1, 3 }, { 0, 3 }, { 1, 3 } },
                                                { { -1, 2 }, { -1, 3 }, { 0, 3 }, { 1, 3 } },           { { -1.5f, 3 }, { -0.5f, 3 }, { 0.5f, 3 }, { 1.5f, 3 } } };
        const auto r = getLocalBounds().toFloat().reduced (2.0f, 1.0f);
        const float pitch = (r.getHeight() - 9.0f) / 4.0f, box = juce::jmin (17.0f, pitch - 8.0f), across = juce::jmin (25.0f, r.getWidth() / 4.0f);
        int top = 3;
        for (auto& p : places[algorithm]) top = juce::jmin (top, p.row);
        const float lift = 0.5f * pitch * (float) top;          // the shorter ones in the middle
        const auto at = [&] (int op) { const auto& p = places[algorithm][op]; return juce::Point<float> (r.getCentreX() + p.x * across, r.getY() + pitch * ((float) p.row + 0.5f) - lift); };
        const float bus = at (3).y + box * 0.5f + 6.0f;

        g.setColour (dimColour);
        float left = at (3).x, right = left;
        for (int op = 0; op < 4; ++op)
        {
            const auto from = at (op);
            for (int to = 0; to < 4; ++to)
                if (psr::opqFeeds (algorithm, op, to)) g.drawArrow ({ from.translated (0, box * 0.5f), at (to).translated (juce::jlimit (-4.0f, 4.0f, (from.x - at (to).x) * 0.3f), -box * 0.5f) }, 1.2f, 5.0f, 4.0f);
            if (roles[(size_t) op] == ColumnSpec::modulator) continue;
            g.drawLine (from.x, from.y + box * 0.5f, from.x, bus, 1.2f);
            left = juce::jmin (left, from.x); right = juce::jmax (right, from.x);
        }
        g.drawLine (left - 8.0f, bus, right + 8.0f, bus, 1.6f);
        if (feedback)
        {
            const auto one = at (0);
            juce::Path loop;
            loop.startNewSubPath (one.x - box * 0.5f, one.y + 3.0f);
            loop.lineTo (one.x - box * 0.5f - 4.0f, one.y + 3.0f);
            loop.lineTo (one.x - box * 0.5f - 4.0f, one.y - box * 0.5f - 3.5f);
            loop.lineTo (one.x, one.y - box * 0.5f - 3.5f);
            loop.lineTo (one.x, one.y - box * 0.5f);
            g.strokePath (loop, juce::PathStrokeType (1.1f));
        }
        g.setFont (font (11.0f, true));
        for (int op = 0; op < 4; ++op)
        {
            const auto b = juce::Rectangle<float> (box, box).withCentre (at (op));
            const auto role = roles[(size_t) op];
            g.setColour (role == ColumnSpec::mainCarrier ? accent : caseColour);
            g.fillRoundedRectangle (b, 3.0f);
            g.setColour (role == ColumnSpec::modulator ? dimColour : accent);
            g.drawRoundedRectangle (b, 3.0f, 1.2f);
            g.setColour (role == ColumnSpec::mainCarrier ? caseColour : role == ColumnSpec::carrier ? accent : inkColour);
            g.drawText (juce::String (op + 1), b, juce::Justification::centred);
        }
    }
private:
    const juce::Colour accent;
    int algorithm = 0;
    bool feedback = false;
    std::array<ColumnSpec::Role, 4> roles {};
};

// One drum, pad, operator or section: its main controls in a stack, trigger pads, and Edit for the rest.
class Column : public juce::Component
{
public:
    struct Actions { std::function<void()> touch, edit; };

    Column (PsrProcessor& p, int index, const StackRows& rows, Actions a)
        : psr (p), spec (p.instrument->columns[(size_t) index]), pad (index < p.instrument->pads ? index : -1), stack (rows), hasTriggers (p.instrument->isDrums), actions (std::move (a))
    {
        for (int i = 0; i < spec.main.size(); ++i)
            cells.push_back (spec.main[i].isEmpty() || spec.main[i] == "decay" ? nullptr : make (spec.main[i], stack.needsLabel (*p.instrument, spec.main[i], (size_t) i)
                                                                                                        && ! StackRows::labelOf (*p.instrument, spec.main[i]).equalsIgnoreCase (spec.title)));
        for (auto& [name, note] : spec.pads)
        {
            auto* b = triggers.add (new juce::TextButton (name));
            b->setTitle (spec.title + " " + name);
            b->setColour (juce::TextButton::buttonColourId, inkColour);
            b->setColour (juce::TextButton::textColourOffId, caseColour);
            b->setTriggeredOnMouseDown (true);
            b->onClick = [&keyboard = p.keyboard, n = note] { keyboard.noteOn (10, n, 0.9f); keyboard.noteOff (10, n, 0.0f); };
        }
        if (pad >= 0)
        {
            padButton = new PadButton (p.instrument->accent);
            padButton->onClick = [this] { actions.touch(); psr.playPad (pad); };
            triggers.add (padButton);
        }
        for (auto* b : triggers) addAndMakeVisible (b);
        if (! spec.advanced.empty())
        {
            edit.setTitle ("Edit " + spec.title);
            edit.setTooltip ("Show or hide the envelope, effects and other advanced controls");
            edit.setColour (juce::TextButton::buttonOnColourId, p.instrument->accent);
            edit.onClick = [this] { actions.edit(); };
            addAndMakeVisible (edit);
        }
        if (spec.diagram) { diagram = std::make_unique<AlgorithmDiagram> (p.instrument->accent); addAndMakeVisible (*diagram); }
        if (pad >= 0) addMouseListener (this, true);
        refresh (false, false);
    }

    static int heightFor (const Instrument& instrument, const StackRows& stack)
    {
        int h = columnTitle + editHeight + 4 + (instrument.isDrums ? triggerHeight : 0);
        for (auto& row : stack.rows) h += row.height;
        return h;
    }

    void refresh (bool isSelected, bool isEditing)
    {
        if (pad >= 0)
        {
            if (const juce::String id = psr.padDecayId (pad); id != decayId)
            {
                decayId = id;
                cells[(size_t) spec.main.indexOf ("decay")] = make (Instrument::padPrefix (pad) + id, false);
                resized();
            }
            padButton->show (psr.keyboardMode() ? juce::String ("All keys") : juce::MidiMessage::getMidiNoteName (juce::roundToInt (psr.padValue (pad, "note")), true, true, 3), psr.soundName (pad), isSelected);
        }
        const ValueOf value = [this] (const juce::String& id) { return psr.state.getRawParameterValue (id)->load(); };
        if (spec.role)
            if (const auto r = spec.role (value); r != role) { role = r; repaint(); }
        if (diagram != nullptr)
        {
            std::array<ColumnSpec::Role, 4> roles {};
            for (size_t op = 0; op < 4; ++op) roles[op] = psr.instrument->columns[op].role (value);
            diagram->show (juce::roundToInt (value ("algorithm")), value ("feedback") > 0.5f, roles);
        }
        edit.setToggleState (isEditing, juce::dontSendNotification);
        if (selected != isSelected) { selected = isSelected; repaint(); }
    }

    void mouseDown (const juce::MouseEvent& e) override { if (pad >= 0 && e.eventComponent != &edit) actions.touch(); }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (2.0f);
        const auto accent = psr.instrument->accent;
        const auto title = r.withHeight ((float) columnTitle - 4.0f);
        g.setColour (panelColour);
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (selected ? accent : juce::Colour (0xff4a4d54));
        g.fillRoundedRectangle (title, 5.0f);
        if (selected) g.drawRoundedRectangle (r, 5.0f, 1.5f);
        g.setColour (selected ? caseColour : inkColour);
        g.setFont (font (13.0f, true));
        g.drawText (spec.title, title, juce::Justification::centred);
        if (! spec.role) return;
        const bool main = role == ColumnSpec::mainCarrier;      // in the gap over the first knob
        const auto label = juce::Rectangle<float> (r.getX(), (float) columnTitle, r.getWidth(), (float) labelHeight).withSizeKeepingCentre (86.0f, 13.0f);
        g.setColour (accent);
        if (main) g.fillRoundedRectangle (label, 6.0f);
        g.setColour (main ? caseColour : role == ColumnSpec::carrier ? accent : dimColour);
        g.setFont (font (10.0f, true));
        g.drawText (main ? "MAIN CARRIER" : role == ColumnSpec::carrier ? "CARRIER" : "MODULATOR", label, juce::Justification::centred);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (5, 0).withTrimmedTop (columnTitle).withTrimmedBottom (4);
        edit.setBounds (r.removeFromBottom (editHeight).reduced (0, 2));
        if (hasTriggers)
        {
            const auto area = r.removeFromBottom (triggerHeight).reduced (0, 1);
            for (int i = 0; i < triggers.size(); ++i)
                triggers[i]->setBounds (juce::Rectangle<int>::leftTopRightBottom (area.getX(), area.getY() + i * area.getHeight() / triggers.size(), area.getRight(), area.getY() + (i + 1) * area.getHeight() / triggers.size()));
        }
        const int width = juce::jmin (r.getWidth(), 120);
        for (size_t i = 0; i < stack.rows.size(); ++i)
        {
            auto cell = r.removeFromTop (stack.rows[i].height);
            if (i >= cells.size() || cells[i] == nullptr) continue;
            if (! stack.needsLabel (*psr.instrument, spec.main[(int) i], i) && stack.rows[i].height > knobHeight) cell.removeFromTop (labelHeight);
            cells[i]->setBounds (cell.withSizeKeepingCentre (width, cell.getHeight()).withTrimmedBottom (2));
        }
        if (diagram == nullptr) return;
        int y = columnTitle;                                    // in the rows that this column leaves empty
        for (int i = 0; i < spec.main.size(); ++i) y += stack.rows[(size_t) i].height;
        diagram->setBounds (getLocalBounds().reduced (5, 0).withTop (y + 2).withBottom (edit.getY() - 2));
    }

private:
    std::unique_ptr<Control> make (const juce::String& id, bool showLabel)
    {
        const int index = psr.instrument->indexOf (id);
        jassert (index >= 0);
        auto c = std::make_unique<Control> (psr.state, psr.instrument->params[(size_t) index], psr.instrument->accent, showLabel, true);
        addAndMakeVisible (*c);
        if (psr.instrument->canMove (id)) c->follow ([this, id] { return psr.instrument->live (id, [this] (const juce::String& other) { return psr.state.getRawParameterValue (other)->load(); }); });
        return c;
    }

    PsrProcessor& psr;
    const ColumnSpec& spec;
    const int pad;                              // -1 unless this is one of a kit's pads
    const StackRows stack;
    const bool hasTriggers;
    Actions actions;
    std::vector<std::unique_ptr<Control>> cells;
    juce::OwnedArray<juce::Button> triggers;
    PadButton* padButton = nullptr;
    std::unique_ptr<AlgorithmDiagram> diagram;
    juce::TextButton edit { "Edit" };
    juce::String decayId;
    bool selected = false;
    ColumnSpec::Role role = ColumnSpec::modulator;
};
} // namespace

PanelLook::PanelLook()
{
    setColour (juce::BubbleComponent::backgroundColourId, juce::Colour (0xfff0ead8));
    setColour (juce::BubbleComponent::outlineColourId, lineColour);
    setColour (juce::ComboBox::backgroundColourId, caseColour);
    setColour (juce::ComboBox::outlineColourId, lineColour);
    setColour (juce::ComboBox::textColourId, inkColour);
    setColour (juce::PopupMenu::backgroundColourId, panelColour);
    setColour (juce::PopupMenu::textColourId, inkColour);
    setColour (juce::TextButton::textColourOffId, inkColour);
    setColour (juce::TextButton::buttonColourId, juce::Colour (0xff4a4d54));
    setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xfff0ead8));
    setColour (juce::TooltipWindow::textColourId, caseColour);
}

void PanelLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (3.0f);
    const float radius = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f;
    const auto centre = area.getCentre();
    const float angle = start + pos * (end - start);
    const float zero = s.getMinimum() < 0.0 && s.getMaximum() == -s.getMinimum() ? (start + end) * 0.5f : start;
    const juce::PathStrokeType stroke (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    juce::Path track, value;
    track.addCentredArc (centre.x, centre.y, radius - 2, radius - 2, 0, start, end, true);
    value.addCentredArc (centre.x, centre.y, radius - 2, radius - 2, 0, juce::jmin (zero, angle), juce::jmax (zero, angle), true);
    g.setColour (lineColour);
    g.strokePath (track, stroke);
    g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId));
    g.strokePath (value, stroke);

    if (const auto live = s.getProperties()["live"]; ! live.isVoid())      // an LFO or envelope is moving this one
    {
        const float to = start + (float) live * (end - start);
        juce::Path swing;
        swing.addCentredArc (centre.x, centre.y, radius - 2, radius - 2, 0, juce::jmin (to, angle), juce::jmax (to, angle), true);
        g.setColour (inkColour.withAlpha (0.45f));
        g.strokePath (swing, stroke);
        g.setColour (inkColour);
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (centre.getPointOnCircumference (radius - 2, to)));
    }

    g.setColour (juce::Colour (0xff4a4d54));
    g.fillEllipse (juce::Rectangle<float> (radius * 1.3f, radius * 1.3f).withCentre (centre));
    g.setColour (inkColour);
    g.drawLine ({ centre.getPointOnCircumference (radius * 0.2f, angle), centre.getPointOnCircumference (radius * 0.6f, angle) }, 2.0f);
}

void PanelLook::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    auto c = b.findColour (b.getToggleState() ? juce::TextButton::buttonOnColourId : juce::TextButton::buttonColourId);
    if (down) c = c.darker (0.25f); else if (over) c = c.brighter (0.12f);
    const auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (c.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.4f));
    g.fillRoundedRectangle (r, 4.0f);
    if (b.hasKeyboardFocus (false)) { g.setColour (inkColour); g.drawRoundedRectangle (r, 4.0f, 1.5f); }
}

void PanelLook::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setColour ((b.getToggleState() ? caseColour : b.findColour (juce::TextButton::textColourOffId)).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.4f));
    const bool narrow = b.getWidth() < 56 && b.getButtonText().containsChar (' ');          // one word above the other
    g.setFont (font (narrow ? 11.0f : 13.0f, b.getToggleState()));
    g.drawFittedText (narrow ? b.getButtonText().replaceCharacter (' ', '\n') : b.getButtonText(), b.getLocalBounds().reduced (3, 0), juce::Justification::centred, narrow ? 2 : 1, 0.8f);
}

juce::Font PanelLook::getComboBoxFont (juce::ComboBox&) { return font (13.0f); }

void PanelLook::positionComboBoxText (juce::ComboBox& box, juce::Label& text)
{
    const bool narrow = box.getWidth() < 64;                    // no room for the arrow as well
    text.setBorderSize (narrow ? juce::BorderSize<int> (1, 2, 1, 2) : juce::BorderSize<int> (1, 5, 1, 5));
    text.setBounds (2, 1, box.getWidth() - (narrow ? 4 : 18), box.getHeight() - 2);
    text.setFont (getComboBoxFont (box));
}

void PanelLook::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<int> (w, h).toFloat().reduced (0.5f);
    g.setColour (caseColour);
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (box.hasKeyboardFocus (true) ? inkColour : lineColour);
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
    if (w < 64) return;
    juce::Path arrow;
    const float x = (float) w - 11.0f, y = (float) h * 0.5f;
    arrow.addTriangle (x - 4, y - 2, x + 4, y - 2, x, y + 3);
    g.setColour (dimColour);
    g.fillPath (arrow);
}

void PsrEditor::Content::paint (juce::Graphics& g)
{
    g.fillAll (caseColour);
    g.setColour (accent);
    g.setFont (font (22.0f, true));
    g.drawText (title, 14, 6, 230, 34, juce::Justification::left);
    if (getWidth() < 1000) return;
    g.setColour (dimColour);
    g.setFont (font (13.0f));
    g.drawText (subtitle, 240, 8, 260, 34, juce::Justification::left);
}

PsrEditor::PsrEditor (PsrProcessor& p)
    : AudioProcessorEditor (p), psr (p), contentWidth (p.instrument->pads > 0 ? 1240 : p.instrument->columns.size() > 6 ? 860 : 720), keys (p.keyboard, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel (&look);
    const auto& instrument = *p.instrument;
    content.title = instrument.name;
    content.subtitle = instrument.subtitle;
    content.accent = instrument.accent;
    addAndMakeVisible (content);

    auto bar = juce::Rectangle<int> (contentWidth > 1000 ? 510 : 235, 10, contentWidth - (contentWidth > 1000 ? 520 : 245), 30);
    const bool kit = instrument.pads > 0;
    if (kit) { init.setButtonText ("New Kit"); save.setButtonText ("Save Kit..."); }
    init.setBounds (bar.removeFromRight (kit ? 85 : 60).reduced (2, 0));
    save.setBounds (bar.removeFromRight (kit ? 95 : 80).reduced (2, 0));
    next.setBounds (bar.removeFromRight (34).reduced (2, 0));
    previous.setBounds (bar.removeFromLeft (34).reduced (2, 0));
    patch.setBounds (bar.reduced (2, 0));
    previous.setTitle ("Previous patch");
    next.setTitle ("Next patch");
    patch.setTooltip ("Choose a factory patch or one of your own");
    init.setTooltip (kit ? "Start an empty kit, then add instruments to it" : "Start a new patch from plain settings");
    patch.onClick = [this] { showPatchMenu(); };
    previous.onClick = [this] { stepPatch (-1); };
    next.onClick = [this] { stepPatch (1); };
    save.onClick = [this] { savePatch(); };
    init.onClick = [this]
    {
        if (psr.instrument->pads > 0) { newKit(); return; }
        Patch plain { "Init", {} };
        for (auto& d : psr.instrument->params) plain.values.push_back (d.initial);
        psr.loadPatch (plain);
    };
    for (auto* b : { &previous, &patch, &next, &save, &init }) content.addAndMakeVisible (b);

    scope = std::make_unique<Scope> (p.output, instrument.accent);
    scope->setBounds (8, headerHeight, contentWidth - 16, scopeHeight - 4);
    content.addAndMakeVisible (*scope);

    const StackRows stack (instrument);
    const int count = (int) instrument.columns.size();
    columnsHeight = Column::heightFor (instrument, stack);
    if (stack.hasKey)
    {
        key = std::make_unique<KeyColumn> (stack);
        content.addAndMakeVisible (*key);
        key->setBounds (8, columnsTop, KeyColumn::width, columnsHeight);
    }
    for (int i = 0; i < count; ++i)
    {
        auto* column = columns.add (new Column (p, i, stack, { [this, i] { select (i); }, [this, i] { toggleEdit (i); } }));
        content.addAndMakeVisible (column);
    }
    layoutColumns();
    if (instrument.pads > 0) addSoundBar();
    if (! instrument.isDrums)
    {
        keys.setAvailableRange (36, 96);
        keys.setKeyWidth ((float) (contentWidth - 20) / 36.0f);     // 36 white keys
        content.addAndMakeVisible (keys);
    }

    if (instrument.keyPanel)
    {
        keys.setAvailableRange (24, 108);
        keys.setKeyWidth ((float) (contentWidth - 20 - keyPanelWidth) / 50.0f);         // 50 white keys
        content.addChildComponent (keys);
    }

    setResizable (true, true);
    rebuildAdvanced();
    timerCallback();
    startTimerHz (8);
}

PsrEditor::~PsrEditor() { setLookAndFeel (nullptr); }

// Side by side, leaving out pads that aren't in the kit.
void PsrEditor::layoutColumns()
{
    const int pads = psr.instrument->pads, left = 8 + (key != nullptr ? KeyColumn::width : 0), across = contentWidth - 8 - left;
    int count = 0, at = 0;
    for (int i = 0; i < columns.size(); ++i) count += i >= pads || psr.inKit (i);
    const float width = juce::jmin ((float) across / (float) count, pads > 0 ? 96.0f : (float) across);
    for (int i = 0; i < columns.size(); ++i)
    {
        columns[i]->setVisible (i >= pads || psr.inKit (i));
        if (! columns[i]->isVisible()) continue;
        const int x = left + juce::roundToInt ((float) at++ * width);
        columns[i]->setBounds (x, columnsTop, left + juce::roundToInt ((float) at * width) - x, columnsHeight);
    }
}

void PsrEditor::resized()
{
    const float scale = (float) getWidth() / (float) contentWidth;
    content.setTransform (juce::AffineTransform::scale (scale));
    if (! fitting) zoom = scale;
}

// Sizes the window to what is open, at the user's zoom or whatever smaller one the screen allows.
void PsrEditor::fitWindow()
{
    const juce::ScopedValueSetter<bool> guard (fitting, true);
    const int height = content.getHeight();
    float scale = zoom;
    if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        scale = juce::jlimit (0.5f, scale, (float) (display->userBounds.getHeight() - 120) / (float) height);
    getConstrainer()->setFixedAspectRatio ((double) contentWidth / height);
    getConstrainer()->setSizeLimits (contentWidth / 2, height / 2, contentWidth * 2, height * 2);
    setSize (juce::roundToInt ((float) contentWidth * scale), juce::roundToInt ((float) height * scale));
    resized();
}

void PsrEditor::timerCallback()
{
    patch.setButtonText (psr.patchName() + (psr.patchEdited() ? " (edited)" : ""));
    const bool kit = psr.instrument->pads > 0;
    if (kit && psr.padsInKit() != shownPads)                    // added, removed, or another kit loaded
    {
        shownPads = psr.padsInKit();
        const int pads = psr.instrument->pads, from = juce::jlimit (0, pads - 1, psr.selected);
        for (int d = 0; d < pads && ! psr.inKit (psr.selected); ++d)
            for (int pad : { from - d, from + d }) if (psr.inKit (pad)) { psr.selected = pad; break; }
        if (shownPads == 0) psr.editing = psr.editingAll = false;
        layoutColumns();
        rebuildAdvanced();
        emptyKit.setVisible (shownPads == 0);
        for (juce::Component* c : { (juce::Component*) &soundTitle, (juce::Component*) &previousSound, (juce::Component*) &sound, (juce::Component*) &nextSound, (juce::Component*) &play,
                                    (juce::Component*) &saveSoundButton, (juce::Component*) &copy, (juce::Component*) &remove }) c->setEnabled (shownPads != 0);
        paste.setEnabled (shownPads != 0 && ! clipboard.values.empty());
        add.setEnabled (shownPads != (1 << pads) - 1);
    }
    if (kit && psr.keyboardMode() != shownKeys) rebuildAdvanced();
    if (psr.editing && panelsNow() != shownPanels) rebuildAdvanced();
    for (int i = 0; i < columns.size(); ++i)
        static_cast<Column*> (columns[i])->refresh ((i == psr.selected && kit) || (i == psr.editedColumn() && psr.editing), i == psr.editedColumn() && psr.editing);
    if (psr.editing && lfosNow() != shownLfos) rebuildAdvanced();
    if (! kit) return;
    if (shownPads == 0) { soundTitle.setText ("Empty kit", juce::dontSendNotification); sound.setButtonText ({}); return; }
    soundTitle.setText ("Pad " + juce::String (psr.selected + 1) + " sound", juce::dontSendNotification);
    sound.setButtonText (psr.soundName (psr.selected) + (psr.soundEdited (psr.selected) ? " (edited)" : ""));
}

void PsrEditor::select (int column)
{
    if (column == psr.selected) return;
    psr.selected = column;
    if (psr.editing && ! psr.editingAll) rebuildAdvanced();      // All Pads stays open while pads are played and tuned
    timerCallback();
}

void PsrEditor::toggleEdit (int column)
{
    psr.editing = ! (psr.editing && psr.editedColumn() == column);
    psr.editingAll = psr.editing && psr.instrument->pads > 0 && column >= psr.instrument->pads;
    if (psr.instrument->pads == 0 || column < psr.instrument->pads) psr.selected = column;
    rebuildAdvanced();
    timerCallback();
}

int PsrEditor::lfosNow() const
{
    int bits = psr.openLfos << Instrument::moreLfos;
    for (int n = 0; n < Instrument::moreLfos; ++n) if (psr.hasLfo (n)) bits |= 1 << n;
    return bits;
}

// A kit's pad only shows the panels of its engine.
bool PsrEditor::isShown (const PanelSpec& spec) const
{
    if (spec.engine >= 0 && spec.engine != juce::roundToInt (psr.padValue (psr.selected, "engine"))) return false;
    return ! spec.when || spec.when ([this] (const juce::String& id) { return psr.state.getRawParameterValue (id)->load(); });
}

int PsrEditor::panelsNow() const
{
    int bits = 0, bit = 0;
    for (auto& row : psr.instrument->columns[(size_t) psr.editedColumn()].advanced) for (auto& spec : row) bits |= (isShown (spec) ? 1 : 0) << bit++;
    return bits;
}

// Shows the selected column's advanced rows, or none, and lays out what sits below them.
void PsrEditor::rebuildAdvanced()
{
    const auto& instrument = *psr.instrument;
    panels.clear();
    shownLfos = lfosNow();
    bool lfoBar = false;
    int y = columnsTop + columnsHeight + (instrument.pads > 0 ? soundBarHeight : 0);
    if (psr.editing)
    {
        shownPanels = panelsNow();
        for (auto& row : instrument.columns[(size_t) psr.editedColumn()].advanced)
        {
            if (const int n = row.front().lfo; n >= 0)
            {
                if (! lfoBar)
                {
                    lfoBar = true;
                    auto* bar = panels.add (new LfoBar (psr));
                    content.addAndMakeVisible (bar);
                    bar->setBounds (8, y, contentWidth - 16, LfoBar::height);
                    y += LfoBar::height;
                }
                if (! psr.hasLfo (n) || ((psr.openLfos >> n) & 1) == 0) continue;
            }
            std::vector<Panel*> strip;
            float total = 0.0f;
            for (auto& spec : row)
            {
                if (! isShown (spec)) continue;
                auto* panel = new Panel (psr, spec);
                panels.add (panel);
                content.addAndMakeVisible (panel);
                strip.push_back (panel);
                total += panel->weight;
            }
            const float unit = juce::jmin (100.0f, (float) (contentWidth - 16) / total);        // a short row needn't fill the width
            float x = 8.0f;
            for (auto* panel : strip)
            {
                panel->setBounds (juce::Rectangle<float> (x, (float) y, unit * panel->weight, (float) rowHeight).toNearestInt());
                x += unit * panel->weight;
            }
            y += rowHeight;
        }
    }
    if (! instrument.isDrums)
    {
        keys.setBounds (10, y + 4, contentWidth - 20, footerHeight - 8);
        y += footerHeight - 6;
    }
    shownKeys = psr.keyboardMode();
    if (instrument.keyPanel) { keys.setVisible (shownKeys); keyboardMode.setToggleState (shownKeys, juce::dontSendNotification); }
    if (shownKeys)
    {
        auto* panel = panels.add (new Panel (psr, *instrument.keyPanel));
        content.addAndMakeVisible (panel);
        panel->setBounds (8, y, keyPanelWidth, rowHeight);
        keys.setBounds (8 + keyPanelWidth + 4, y + 3, contentWidth - 20 - keyPanelWidth, rowHeight - 6);
        y += rowHeight;
    }
    content.setSize (contentWidth, y + 6);
    fitWindow();
}

void PsrEditor::addSoundBar()
{
    soundBarTop = columnsTop + columnsHeight;
    auto bar = juce::Rectangle<int> (12, soundBarTop + 3, contentWidth - 24, 30);
    soundTitle.setFont (font (14.0f, true));
    soundTitle.setColour (juce::Label::textColourId, inkColour);
    soundTitle.setBounds (bar.removeFromLeft (110));
    previousSound.setBounds (bar.removeFromLeft (34).reduced (2, 0));
    sound.setBounds (bar.removeFromLeft (300).reduced (2, 0));
    nextSound.setBounds (bar.removeFromLeft (34).reduced (2, 0));
    bar.removeFromLeft (10);
    play.setBounds (bar.removeFromLeft (70).reduced (2, 0));
    saveSoundButton.setBounds (bar.removeFromLeft (120).reduced (2, 0));
    copy.setBounds (bar.removeFromLeft (70).reduced (2, 0));
    paste.setBounds (bar.removeFromLeft (70).reduced (2, 0));
    keyboardMode.setBounds (bar.withTrimmedRight (240).withSizeKeepingCentre (124, bar.getHeight()).reduced (2, 0));
    keyboardMode.setTitle ("Keyboard Mode");
    keyboardMode.setTooltip ("Play the whole kit as one instrument: every pad sounds on every key, higher or lower. Off: each pad has its own note");
    keyboardMode.setColour (juce::TextButton::buttonOnColourId, psr.instrument->accent);
    keyboardMode.onClick = [this] { psr.setKeyboardMode (! psr.keyboardMode()); timerCallback(); };
    previousSound.setTitle ("Previous sound");
    nextSound.setTitle ("Next sound");
    play.setTriggeredOnMouseDown (true);
    add.setBounds (bar.removeFromRight (150).reduced (2, 0));
    remove.setBounds (bar.removeFromRight (90).reduced (2, 0));
    add.setTooltip ("Add an instrument to the kit. There is room for 16");
    remove.setTooltip ("Take the selected instrument out of the kit. Add Instrument can put it back");
    add.onClick = [this] { showAddMenu(); };
    remove.onClick = [this] { psr.removePad (psr.selected); timerCallback(); };
    emptyKit.setText ("This kit is empty. Use Add Instrument to build it.", juce::dontSendNotification);
    emptyKit.setFont (font (16.0f));
    emptyKit.setColour (juce::Label::textColourId, dimColour);
    emptyKit.setJustificationType (juce::Justification::centred);
    emptyKit.setInterceptsMouseClicks (false, false);
    emptyKit.setBounds (0, columnsTop, contentWidth, columnsHeight);
    content.addChildComponent (emptyKit);
    sound.setTooltip ("Choose a sound for this pad. Its note, choke group and pan stay as they are");
    saveSoundButton.setTooltip ("Save this pad's sound on its own, to use on any pad in any kit");
    copy.setTooltip ("Copy this pad's sound");
    paste.setTooltip ("Replace this pad's sound with the copied one");
    paste.setEnabled (false);

    sound.onClick = [this] { showSoundMenu(); };
    previousSound.onClick = [this] { stepSound (-1); };
    nextSound.onClick = [this] { stepSound (1); };
    play.onClick = [this] { psr.playPad (psr.selected); };
    saveSoundButton.onClick = [this] { saveSound(); };
    copy.onClick = [this] { clipboard = psr.soundOn (psr.selected); paste.setEnabled (true); };
    paste.onClick = [this] { psr.loadSound (psr.selected, clipboard); psr.playPad (psr.selected); timerCallback(); };
    content.addAndMakeVisible (soundTitle);
    for (auto* b : { &previousSound, &sound, &nextSound, &play, &saveSoundButton, &copy, &paste, &keyboardMode, &add, &remove }) content.addAndMakeVisible (b);
}

juce::Array<juce::File> PsrEditor::userPatches() const
{
    auto files = psr.patchFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + PsrProcessor::patchExtension);
    files.sort();
    return files;
}

juce::Array<juce::File> PsrEditor::userSounds() const
{
    auto files = psr.soundFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + PsrProcessor::soundExtension);
    files.sort();
    return files;
}

void PsrEditor::showSoundMenu()
{
    juce::PopupMenu menu;
    listSounds (menu, psr.soundName (psr.selected), [this] (const Sound& s) { psr.loadSound (psr.selected, s); psr.playPad (psr.selected); timerCallback(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (sound).withDeletionCheck (*this));
}

void PsrEditor::showAddMenu()
{
    juce::PopupMenu menu;
    const auto added = [this] (int pad) { if (pad < 0) return; psr.selected = pad; psr.playPad (pad); timerCallback(); };
    if (const int pad = psr.removedPad(); pad >= 0)
        menu.addItem ("Put back " + psr.soundName (pad), [this, added] { added (psr.restorePad()); });
    listSounds (menu, {}, [this, added] (const Sound& s) { added (psr.addPad (s)); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (add).withDeletionCheck (*this));
}

void PsrEditor::newKit()
{
    const auto start = [this] { psr.newKit(); timerCallback(); };
    if (! psr.patchEdited()) { start(); return; }
    question = juce::AlertWindow::showScopedAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle ("New kit")
        .withMessage ("Changes to \"" + psr.patchName() + "\" haven't been saved. Start a new kit anyway?").withButton ("New Kit", 1).withButton ("Cancel", 0).withAssociatedComponent (this),
        [start] (int result) { if (result == 1) start(); });        // closing the editor withdraws the question
}

void PsrEditor::listSounds (juce::PopupMenu& menu, const juce::String& current, std::function<void (const Sound&)> use)
{
    juce::String category;
    int inColumn = 0;
    for (auto& s : psr.instrument->sounds)
    {
        if (s.category != category)
        {
            if (inColumn > 14) { menu.addColumnBreak(); inColumn = 0; }
            menu.addSectionHeader (s.category);
            category = s.category;
        }
        menu.addItem (s.name, true, s.name == current, [&s, use] { use (s); });
        ++inColumn;
    }
    menu.addColumnBreak();
    menu.addSectionHeader ("My sounds");
    const auto files = userSounds();
    for (auto& file : files) menu.addItem (file.getFileNameWithoutExtension(), true, file.getFileNameWithoutExtension() == current, [this, file, use] { if (const auto s = psr.readSound (file)) use (*s); });
    if (files.isEmpty()) menu.addItem ("None yet: use Save Sound", false, false, [] {});
    menu.addSeparator();
    menu.addItem ("Show sound folder", [this] { psr.soundFolder().createDirectory(); psr.soundFolder().revealToUser(); });
}

void PsrEditor::stepSound (int delta)
{
    const auto& factory = psr.instrument->sounds;
    const auto files = userSounds();
    const int own = (int) factory.size(), total = own + files.size();
    int index = -1;
    for (int i = 0; i < total && index < 0; ++i)
        if ((i < own ? factory[(size_t) i].name : files[i - own].getFileNameWithoutExtension()) == psr.soundName (psr.selected)) index = i;
    index = index < 0 ? 0 : (index + delta + total) % total;
    if (index < own) psr.loadSound (psr.selected, factory[(size_t) index]);
    else             psr.loadSound (psr.selected, files[index - own]);
    psr.playPad (psr.selected);
    timerCallback();
}

void PsrEditor::saveSound()
{
    const int pad = psr.selected;
    askWhereToSave ("Save sound", psr.soundFolder().getChildFile (juce::File::createLegalFileName (psr.soundName (pad))), PsrProcessor::soundExtension,
                    [this, pad] (const juce::File& file) { return psr.saveSound (pad, file); });
}

void PsrEditor::showPatchMenu()
{
    juce::PopupMenu menu;
    const auto current = psr.patchName();
    const auto& factory = psr.instrument->factory;
    if (factory.front().group.isEmpty()) menu.addSectionHeader ("Factory");
    juce::String heading;
    int rows = 0;
    for (auto& f : factory)
    {
        if (f.group != heading)                                 // columns of about 20, broken between groups
        {
            heading = f.group;
            const auto size = (int) std::count_if (factory.begin(), factory.end(), [&] (auto& other) { return other.group == heading; }) + 1;
            if (rows > 0 && rows + size > 20) { menu.addColumnBreak(); rows = 0; }
            menu.addSectionHeader (heading);
            ++rows;
        }
        ++rows;
        menu.addItem (f.name, true, f.name == current, [this, &f] { psr.loadPatch (f); });
    }
    menu.addColumnBreak();
    menu.addSectionHeader ("My patches");
    const auto files = userPatches();
    for (auto& file : files) menu.addItem (file.getFileNameWithoutExtension(), true, file.getFileNameWithoutExtension() == current, [this, file] { psr.loadPatch (file); });
    if (files.isEmpty()) menu.addItem ("None yet: use Save", false, false, [] {});
    menu.addSeparator();
    menu.addItem ("Show patch folder", [this] { psr.patchFolder().createDirectory(); psr.patchFolder().revealToUser(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (patch).withDeletionCheck (*this));
}

void PsrEditor::stepPatch (int delta)
{
    const auto& factory = psr.instrument->factory;
    const auto files = userPatches();
    const int total = (int) factory.size() + files.size();
    int index = -1;
    for (int i = 0; i < total; ++i)
        if ((i < (int) factory.size() ? factory[(size_t) i].name : files[i - (int) factory.size()].getFileNameWithoutExtension()) == psr.patchName()) { index = i; break; }
    index = index < 0 ? 0 : (index + delta + total) % total;
    if (index < (int) factory.size()) psr.loadPatch (factory[(size_t) index]);
    else                              psr.loadPatch (files[index - (int) factory.size()]);
}

void PsrEditor::savePatch()
{
    const auto name = juce::File::createLegalFileName (psr.patchName().fromLastOccurrenceOf (": ", false, false));
    askWhereToSave (psr.instrument->pads == 0 ? "Save patch" : "Save kit", psr.patchFolder().getChildFile (name), PsrProcessor::patchExtension,
                    [this] (const juce::File& file) { return psr.savePatch (file); });
}

void PsrEditor::askWhereToSave (const juce::String& title, const juce::File& suggestion, const char* extension, std::function<bool (const juce::File&)> write)
{
    suggestion.getParentDirectory().createDirectory();
    chooser = std::make_unique<juce::FileChooser> (title, suggestion.getSiblingFile (suggestion.getFileName() + extension), juce::String ("*") + extension);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
        [safe = juce::Component::SafePointer<PsrEditor> (this), write = std::move (write), extension] (const juce::FileChooser& c)
        {
            if (safe == nullptr || c.getResult() == juce::File()) return;
            if (! write (c.getResult().withFileExtension (extension)))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Not saved", "The file could not be written: " + c.getResult().getFullPathName());
        });
}
