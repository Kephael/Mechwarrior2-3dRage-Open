// main() for both programs: the command-line tool, and the windowed one a player
// double-clicks (MECH2_GUI_ENTRY: Windows' mech2w.exe and the macOS bundle).
int mech2_main(int argc, char** argv);
int mech2_gui_main(int argc, char** argv);

int main(int argc, char** argv) {
#ifdef MECH2_GUI_ENTRY
    return mech2_gui_main(argc, argv);
#else
    return mech2_main(argc, argv);
#endif
}
