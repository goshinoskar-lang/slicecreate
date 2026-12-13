// UI stress test: every record x chop mode x slice count x many re-chops must paint
// quickly and never hang (guards against the flag-layout freeze).
#include "../Source/PluginEditor.h"
static void pump (SliceCrateProcessor& p)
{
    for (int i = 0; i < 200 && (p.isLoading() || p.getSample() == nullptr); ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
}
int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    SliceCrateProcessor p;
    pump (p);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true);
    auto paint = [&] { juce::Graphics g (img); ed->paintEntireComponent (g, true); };

    double worst = 0; int frames = 0;
    for (int r = 0; r < 6; ++r)
    {
        p.loadRecord (r); pump (p);
        for (int m = 0; m < 3; ++m)
            for (int n : { 4, 8, 16 })
            {
                p.setChopMode ((ChopMode) m);
                p.setNumSlices (n);
                for (int k = 0; k < 10; ++k)
                {
                    p.rechop();
                    auto t0 = juce::Time::getMillisecondCounterHiRes();
                    paint();
                    worst = juce::jmax (worst, juce::Time::getMillisecondCounterHiRes() - t0);
                    ++frames;
                }
            }
    }
    std::cout << frames << " re-chops painted, worst frame (cache rebuild) " << worst << " ms\n";

    // Steady state while playing: cached frames
    auto t0 = juce::Time::getMillisecondCounterHiRes();
    for (int i = 0; i < 30; ++i) paint();
    std::cout << "steady-state full repaint: " << (juce::Time::getMillisecondCounterHiRes() - t0) / 30 << " ms\n";

    // Back button walks history
    int before = (int) p.canGoBack();
    p.digRandom ({}); pump (p);
    auto id = p.getSample()->record.id;
    auto pad0 = p.getPad (0);
    p.digRandom ({}); pump (p);
    p.goBack(); pump (p);
    bool ok = p.getSample()->record.id == id && p.getPad (0).start == pad0.start && p.getPad (0).end == pad0.end;
    std::cout << (ok ? "ok" : "FAIL") << ": BACK returns to the previous record with its chops (history before: " << before << ")\n";
    return ok ? 0 : 1;
}
