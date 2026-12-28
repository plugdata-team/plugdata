// The text editor of a comment, message or object box has to break lines where the box's own text does,
// or the text jumps and loses lines when the editor opens.

class TextEditorWrapTest : public PlugDataUnitTest
{
public:
    TextEditorWrapTest(PluginEditor* editor) : PlugDataUnitTest(editor, "Text Editor Wrap Test")
    {
    }

private:
    void perform() override
    {
        // The spaces of a monospaced font are wide enough to make a difference show
        editor->pd->setTheme("classic", true);

        String patch = "#N canvas 100 100 700 500 12;\n";
        for (auto const* type : { "text", "msg", "obj" }) {
            for (int width = 8; width < 40; width++)
                patch += "#X " + String(type) + " 30 30 print the quick brown fox jumps over a_long_symbol_that_has_to_be_broken_up, f " + String(width) + ";\n";
        }

        auto* cnv = editor->getTabComponent().openPatch(patch);
        bool const opened = cnv && cnv->objects.size() == 96;

        if (opened) {
            beginTest("Text editors take up as many lines as their box");
            for (auto* obj : cnv->objects)
                checkEditor(obj);
        }

        if (cnv)
            editor->getTabComponent().closeTab(cnv);
        editor->pd->setTheme(SettingsFile::getInstance()->getProperty<String>("theme"), true);
        signalDone(opened);
    }

    void checkEditor(Object* obj)
    {
        auto const boxHeight = obj->gui->getHeight();
        obj->showEditor();

        if (auto* textEditor = TestHelpers::findChildOfType<TextEditor>(obj->gui.get())) {
            auto const lineHeight = textEditor->getTextBounds({ 0, 1 }).getBounds().getHeight();
            auto const spareHeight = boxHeight - textEditor->getTextBounds({ 0, textEditor->getTotalNumChars() }).getBounds().getHeight();
            expect(spareHeight >= 0 && spareHeight < lineHeight, obj->gui->getType().toString() + " that is " + String(obj->gui->getWidth()) + " px wide wraps differently in its editor");
        } else {
            expect(false, "no editor for " + obj->gui->getType().toString());
        }

        obj->hideEditor();
    }
};
