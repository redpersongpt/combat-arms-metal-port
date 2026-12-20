#pragma once
// Reuse the game's textures/font and UI command routing, at the screen's 1024x768 design scale.
inline CUIControl* NativeUIButton(CUIControl* root, CUIControl* button, CUIControl* label,
    IUICommandTarget* target, const char* name, const wchar_t* text, int x,int y,int width) {
    if(!button || !label)return NULL;
    CUIControl* b=button->CreateInstance();
    b->SetControlName(const_cast<char*>(name)); b->SetCommandID(0); b->SetWidth(width); b->SetHeight(24);
    b->SetVisible(true); b->SetEnable(true); b->SetEnableMouseEvent(true); b->SetCommandTarget(target);
    CUIControl* t=label->CreateInstance(); t->SetControlName("native_label"); t->SetText(text);
    t->SetWidth(width-8); t->SetHeight(20); t->SetVisible(true); t->SetEnable(false); t->SetEnableMouseEvent(false);
    b->AddControl(t,LTIntPt(4,3)); root->AddControl(b,LTIntPt(x,y));
    return b;
}
inline void NativeUIButtonText(CUIControl* root,const char* name,const wchar_t* text) {
    CUIControl* b=root->GetChildControlByName(name);
    if(b) { CUIControl* t=b->GetChildControlByName("native_label"); if(t)t->SetText(text); }
}
