#pragma once
class QGuiApplication;

// What every app of ours does when it starts, so that they all behave alike on the tablet
namespace Kit {
void beforeApp();                    // call first: settings Qt reads as it starts
void setUp(QGuiApplication &app);    // then this, with the app made
}
