// Adjacent sectors with non-overlapping populations. Model sector membership
// only, retaining the pinned 1.6 sector entry code and its extra sort.
struct CClientStreamSector {
    list<CClientStreamElement*> items;
    bool active=false;
    bool IsActivated() const {return active;}
    void SetActivated(bool value){active=value;}
    auto Begin(){return items.begin();}
    auto End(){return items.end();}
    void RemoveElements(list<CClientStreamElement*>* dest) {for(auto e:items)dest->remove(e);}
    void AddElements(list<CClientStreamElement*>* dest) {dest->insert(dest->end(),items.begin(),items.end());}
    void CompareSurroundings(CClientStreamSector* target,list<CClientStreamSector*>*,list<CClientStreamSector*>* delta,bool) {
        delta->clear();
        delta->push_back(target);
    }
};
