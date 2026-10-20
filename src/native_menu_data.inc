// Recovered .data pages for MW2.DLL c0509cef...; item stride 0x14.
constexpr std::array<NativeMenuItem, 6> kItems0{{ // 0x10198c78
    {K::Submenu, "Abort Mission", C::None, S::Count, 1, 0, ""},
    {K::Submenu, "Graphics", C::None, S::Count, 2, 0, ""},
    {K::Submenu, "Audio Ctrl", C::None, S::Count, 3, 0, ""},
    {K::Submenu, "Combat Variables", C::None, S::Count, 4, 0, ""},
    {K::Submenu, "Flee to Windows", C::None, S::Count, 5, 0, ""},
    {K::Accept, "Accept (Esc to cancel)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems1{{ // 0x101989c8
    {K::Label, "Confirmation requested", C::None, S::Count, -1, 0, ""},
    {K::Value, "Accept (Esc to cancel)", C::Abort, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 4> kItems2{{ // 0x10199860
    {K::Value, "Textured Sky", C::Choice, S::TexturedSky, -1, 0, ""},
    {K::Value, "Textured Ground", C::Choice, S::TexturedGround, -1, 0, ""},
    {K::Value, "Filter Textures", C::Choice, S::FilterTextures, -1, 0, ""},
    {K::Accept, "Accept (Esc to cancel)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 4> kItems3{{ // 0x10199588
    {K::Value, "Music", C::Slider, S::Music, -1, 0, ""},
    {K::Value, "Sound Effects", C::Slider, S::Effects, -1, 0, ""},
    {K::Value, "Voice", C::Slider, S::Voice, -1, 0, ""},
    {K::Accept, "Accept (Esc to cancel)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 6> kItems4{{ // 0x10199360
    {K::Value, "Object textmaps", C::Choice, S::ObjectTextmaps, -1, 0, ""},
    {K::Value, "Terrain textmaps", C::Choice, S::TerrainTextmaps, -1, 0, ""},
    {K::Value, "Display detail", C::Choice, S::DisplayDetail, -1, 0, ""},
    {K::Value, "Object density", C::Choice, S::ObjectDensity, -1, 0, ""},
    {K::Value, "Explosion chunks", C::Choice, S::ExplosionChunks, -1, 0, ""},
    {K::Accept, "Accept (Esc to cancel)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems5{{ // 0x10198b20
    {K::Label, "Confirm your cowardice", C::None, S::Count, -1, 0, ""},
    {K::Value, "Accept (Esc to cancel)", C::Flee, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 5> kItems6{{ // 0x10198fb0
    {K::Toggle, "Light Amplification", C::Choice, S::LightAmplification, -1, 0, ""},
    {K::Toggle, "Image Emhancement", C::Choice, S::ImageEnhancement, -1, 0, ""},
    {K::Toggle, "HUD", C::Choice, S::Hud, -1, 0, ""},
    {K::Toggle, "Auto Eject", C::Choice, S::AutoEject, -1, 0, ""},
    {K::Exit, "(Esc to exit)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 8> kItems7{{ // 0x10195848
    {K::Submenu, "Change Formation", C::FormationStatus, S::Count, 8, 0, ""},
    {K::Submenu, "Command Point 2", C::CommandStatus, S::Count, 9, 1, ""},
    {K::Submenu, "Command Point 3", C::CommandStatus, S::Count, 10, 2, ""},
    {K::Submenu, "Command Point 4", C::CommandStatus, S::Count, 11, 3, ""},
    {K::Submenu, "Command Point 5", C::CommandStatus, S::Count, 12, 4, ""},
    {K::Submenu, "Command All", C::CommandStatus, S::Count, 13, 0, ""},
    {K::Exit, "(Esc to exit)", C::None, S::Count, -1, 0, ""},
    {K::Label, "NO STAR MATES", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 8> kItems8{{ // 0x10195038
    {K::Label, "Current Form:", C::FormationStatus, S::Count, -1, 0, ""},
    {K::Action, "Echelon Left", C::Formation, S::Count, -1, 0, ""},
    {K::Action, "Echelon Right", C::Formation, S::Count, -1, 1, ""},
    {K::Action, "Line Abreast", C::Formation, S::Count, -1, 2, ""},
    {K::Action, "Line Astern", C::Formation, S::Count, -1, 3, ""},
    {K::Action, "V Form", C::Formation, S::Count, -1, 4, ""},
    {K::Action, "Wedge", C::Formation, S::Count, -1, 5, ""},
    {K::Exit, "(Esc to exit)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 7> kItems9{{ // 0x101952e8
    {K::Label, "Status:", C::CommandStatus, S::Count, -1, 1, ""},
    {K::Action, "Attack My Target", C::Order, S::Count, -1, 2, ""},
    {K::Action, "Defend My Target", C::Order, S::Count, -1, 7, ""},
    {K::Action, "Join Formation", C::Order, S::Count, -1, 5, ""},
    {K::Action, "Engage at Will", C::Order, S::Count, -1, 3, ""},
    {K::Action, "Shutdown", C::Order, S::Count, -1, 11, ""},
    {K::Exit, "(Esc to exit)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 7> kItems10{{ // 0x10195440
    {K::Label, "Status:", C::CommandStatus, S::Count, -1, 2, ""},
    {K::Action, "Attack My Target", C::Order, S::Count, -1, 2, ""},
    {K::Action, "Defend My Target", C::Order, S::Count, -1, 7, ""},
    {K::Action, "Join Formation", C::Order, S::Count, -1, 5, ""},
    {K::Action, "Engage at Will", C::Order, S::Count, -1, 3, ""},
    {K::Action, "Shutdown", C::Order, S::Count, -1, 11, ""},
    {K::Exit, "(Esc to exit)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 7> kItems11{{ // 0x10195598
    {K::Label, "Status:", C::CommandStatus, S::Count, -1, 3, ""},
    {K::Action, "Attack My Target", C::Order, S::Count, -1, 2, ""},
    {K::Action, "Defend My Target", C::Order, S::Count, -1, 7, ""},
    {K::Action, "Join Formation", C::Order, S::Count, -1, 5, ""},
    {K::Action, "Engage at Will", C::Order, S::Count, -1, 3, ""},
    {K::Action, "Shutdown", C::Order, S::Count, -1, 11, ""},
    {K::Exit, "(Esc to exit)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 7> kItems12{{ // 0x101956f0
    {K::Label, "Status:", C::CommandStatus, S::Count, -1, 4, ""},
    {K::Action, "Attack My Target", C::Order, S::Count, -1, 2, ""},
    {K::Action, "Defend My Target", C::Order, S::Count, -1, 7, ""},
    {K::Action, "Join Formation", C::Order, S::Count, -1, 5, ""},
    {K::Action, "Engage at Will", C::Order, S::Count, -1, 3, ""},
    {K::Action, "Shutdown", C::Order, S::Count, -1, 11, ""},
    {K::Exit, "(Esc to exit)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 7> kItems13{{ // 0x10195190
    {K::Label, "Status:", C::CommandStatus, S::Count, -1, 0, ""},
    {K::Action, "Attack My Target", C::Order, S::Count, -1, 2, ""},
    {K::Action, "Defend My Target", C::Order, S::Count, -1, 7, ""},
    {K::Action, "Join Formation", C::Order, S::Count, -1, 5, ""},
    {K::Action, "Engage at Will", C::Order, S::Count, -1, 3, ""},
    {K::Action, "Shutdown", C::Order, S::Count, -1, 11, ""},
    {K::Exit, "(Esc to exit)", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 15> kItems14{{ // 0x10198568
    {K::Submenu, "About Dorcs", C::None, S::Count, 15, 0, ""},
    {K::Submenu, "John A. Clarke", C::None, S::Count, 16, 0, ""},
    {K::Submenu, "Michael H. Douglas", C::None, S::Count, 17, 0, ""},
    {K::Submenu, "Scott T. Etherton", C::None, S::Count, 18, 0, ""},
    {K::Submenu, "Sverre H. Huseby", C::None, S::Count, 19, 0, ""},
    {K::Submenu, "Dan Kamins", C::None, S::Count, 20, 0, ""},
    {K::Submenu, "John Keating", C::None, S::Count, 21, 0, ""},
    {K::Submenu, "John Miles", C::None, S::Count, 22, 0, ""},
    {K::Submenu, "Tim Morten", C::None, S::Count, 23, 0, ""},
    {K::Submenu, "Bob Mortensen", C::None, S::Count, 24, 0, ""},
    {K::Submenu, "Eric Peterson", C::None, S::Count, 25, 0, ""},
    {K::Submenu, "Dan Stanfill", C::None, S::Count, 26, 0, ""},
    {K::Submenu, "David White", C::None, S::Count, 27, 0, ""},
    {K::Submenu, "Dave Zobel", C::None, S::Count, 28, 0, ""},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems15{{ // 0x10197298
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "Hi MW2 Fans,\n\nWelcome to the MW2 Sim Programmer Dorcs Web page.  We hope you'll spend a few minutes here to learn a bit about us.  Basically, we are just a bunch of guys who love to code. We get positively giddi watching the source files stream in after a well timed dorcs co.  We spend hours debating age old questions such as \"Which came first wasm or unwasm?\", \"Why do our game designers insist on using DOS Edit?\" and \"What does booyow mean?\".  Uh oh, here comes the \"ALL CLEAR FOR DORCS!\" signal.  We better get back to coding.\n\nSo long for now, \n\nMW2 Programmers"},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems16{{ // 0x101973f0
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "Hi MW2 fans,\n\nI can't believe it finally over.  My tour of duty has been 18 months long.  I am looking forward to spending lots of time with my wife Carol Codekas and our son John Taylor.  Taylor became the official MechBaby when he was born seven months ago.  The delivery went smoothly except that in all the excitement I dropped my laptop and lost a few days worth of source code.\n\nThanks to Bill, Dr. Bob and HP for keeping me sane and sober. Thanks Carol for your patience and Grandma Clarke and Codekas for babysitting Taylor. Hi John Clarke Sr! I have one last announcement for old time's sake.\n\nATTENTION ALL PROGRAMMERS! ALL CLEAR FOR DORCS CO! GET GIDDI TOO!"},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems17{{ // 0x10197548
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "    If I had known six months ago how crazy working on MWII was going to be, I'm not sure I would have done it. But, after countless late nights and thousands of ornery bugs, we've finally got a killer game.\n    I'd like to thank John Spinale and Josh Resnick for bringing me on. They've put together the best development team anywhere, and I'm glad to have the opportunity to work with them.\n    Most of all, I'd like to thank my wife Rosaline for her infinite patience. Not everyone would understand postponing a honeymoon for a game.\n\n-- Michael H. Douglas     DEI/FEIF\n    mdouglas@activision.com\n\nP.S. - No, I'm not THAT Michael Douglas."},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems18{{ // 0x101976a0
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "I just love to code.  That's all there is to it."},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems19{{ // 0x101977f8
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "We don't know much about this guy except that he lives in Norway and probably has a thick Norwegian accent.  He wrote some handy freeware called GifSave and was kind enough to post it on the net.  You can thank him personally at sverrehu@ifi.uio.no for the cool high res screen shots.\n"},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems20{{ // 0x10197950
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "  Thanks to all!\n  I'd take better advantage of my DORCSOpportunity (TM) here, except for the fact that I have 34 bugs to fix.\n  By the way, I wrote the NetDemo network shell.\n  If you liked it, I'd love to hear from you.\n--\ndkamins@husc.harvard.edu\n"},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems21{{ // 0x10197aa8
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "John drew on his experience defending his turf and scrapping in the gutters as a kid in San Antonio's roughest neighborhood, \"Alamo Heights\", to create the battle AI for MechWarrior.  A Mac guy living in a hostile PC world, he is naturally short tempered and combative.  For the part of drill instructor John was influenced heavily by his big sister, Paula, as well as huge doses of MSG.  He welcomes your criticisms, offers of sympathy, or any reply from those lacking a \"Y\" chromosome at Marshall1@aol.com."},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems22{{ // 0x10197c00
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "This guy wrote all the graphics and sound packages (along with John Lemberger) We could dorcs co his API with confidence because we knew we were getting high quality, efficient and reliable code.  Once we converted to the world of PANES, high res was easy.  The DLL loader just made us giddi.  We even used it for these menus.\n\nThanks to to John for all the support."},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems23{{ // 0x10197d58
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "Tim's Liner Notes\n\nIs it done?  Can I leave my cube?  Where is everybody?\n\nI'm grateful for the friendship of all the people I've worked with on this project, from start to finish.  This project was a labor of love (and at times, war) for everyone who worked on it.\n\nDo you like camping?\n\nTim Morten"},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems24{{ // 0x10197eb0
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "I'm so HONORED!  Only three months on the project and I'm an official DORCS.\n\nOf course I'll have to thank my wife and kids, that is if I can ever remember their names....  Hmmmm, oh yeah.... Thanks Debra (8) and Timmy (4).  But mostly thanks to Helen (], with out your support and help I never would have been able to contribute as much as I have to this ROCKING GAME!\n\nLater,\nBobM"},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems25{{ // 0x10198008
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "Eric no longer works here but he is really the grand-pappy of the Sim engine.  The original concept was his and he single-handedly wrote the first real mode version (including all tools and much of the art).  Without Eric's dedication to Warthink, we would'nt have a snowball's chance in heck of completing this game.\n\nBy the way, if anyone sees Eric, would they mind asking him what \"booyow\" means?"},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems26{{ // 0x10198160
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "We made it!\n\nI want to thank John Spinale, Josh Resnick, and Howard Marks for putting together such a stellar team for this project.\n\nBut more than anything I want to thank my wife Kyung Ah and son D.J. for supporting me during the past seven months and for tolerating my constant absence while we built the coolest game ever!"},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems27{{ // 0x101982b8
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "I just love to code.  That's all there is to it."},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuItem, 2> kItems28{{ // 0x10198410
    {K::Label, "", C::TextBlock, S::Count, -1, 0, "Dave Zobel was last seen plunging into the darkness beyond the Wall of Testosterone."},
    {K::Accept, "This is boring!", C::None, S::Count, -1, 0, ""},
}};
constexpr std::array<NativeMenuPage, 29> kPages{{
    {"MAIN MENU", kItems0, 0},
    {"ABORT MISSION", kItems1, 0},
    {"GRAPHICS", kItems2, 0},
    {"SET AUDIO VOLUME", kItems3, 0},
    {"COMBAT VARIABLES", kItems4, 0},
    {"FLEE TO WINDOWS", kItems5, 0},
    {"SYSTEMS STATUS", kItems6, 0},
    {"COMMAND COMPUTER", kItems7, 0},
    {"CHANGE FORMATION", kItems8, 0},
    {"COMMAND POINT 2", kItems9, 1},
    {"COMMAND POINT 3", kItems10, 2},
    {"COMMAND POINT 4", kItems11, 3},
    {"COMMAND POINT 5", kItems12, 4},
    {"COMMAND ALL", kItems13, 0},
    {"MW2 Programmer Dorcs Page", kItems14, 0},
    {"About Dorcs", kItems15, 0},
    {"John A. Clarke", kItems16, 0},
    {"Michael H. Douglas", kItems17, 0},
    {"Scott T. Etherton", kItems18, 0},
    {"Sverre H. Huseby", kItems19, 0},
    {"Dan Kamins", kItems20, 0},
    {"John Keating", kItems21, 0},
    {"John Miles", kItems22, 0},
    {"Tim Morten", kItems23, 0},
    {"Bob Mortensen", kItems24, 0},
    {"Eric Peterson", kItems25, 0},
    {"Dan Stanfill", kItems26, 0},
    {"David White", kItems27, 0},
    {"Dave Zobel", kItems28, 0},
}};
constexpr std::array<NativeOverlayDescriptor, 6> kDescriptors{{
    {4, 0, 6, 17, {0x4000, 0x3333, 0x10000, 0xcccd}, 280, 250, 10, 2621, 2621, 30802},
    {5, 6, 6, 2, {0x8ccd, 0x547b, 0x10000, 0x9eb8}, -1, 14, 14, 0, 1311, 52429},
    {1, 7, 8, 10, {0x3852, 0x4ccd, 0x10000, 0x999a}, -1, 14, 14, 0, 1311, 26214},
    {7, 9, 8, 10, {0x3852, 0x4ccd, 0x10000, 0x999a}, -1, 14, 14, 0, 1311, 26214},
    {8, 10, 8, 10, {0x3852, 0x4ccd, 0x10000, 0x999a}, -1, 14, 14, 0, 1311, 26214},
    {3, 14, 15, 37, {0x199a, 0x199a, 0xe666, 0xe666}, -1, 16, 1, 0, 1311, 49152},
}};
