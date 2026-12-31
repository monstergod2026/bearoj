#pragma once
#include "oj_question.h"
#include <ctemplate/template.h>
#include <vector>
namespace bear
{
namespace oj
{
namespace view
{
using namespace bear::oj::model;
using std::string;
using std::vector;
class View
{
public:
    View() {}
    ~View() {}
    bool AllAppendHtml(const vector<Question>& arr, string* out_html)
    {
        ctemplate::TemplateDictionary dict("test");
        for (const auto& e : arr)
        {
            ctemplate::TemplateDictionary* sub = dict.AddSectionDictionary("question_list");
            sub->SetValue("number", e.id);
            sub->SetValue("title", e.title);
            sub->SetValue("star", e.level);
        }
        //获取渲染对象
        ctemplate::Template* tp =
            ctemplate::Template::GetTemplate("./template/allquestion.html", ctemplate::DO_NOT_STRIP);
        //渲染
        return tp && tp->Expand(out_html, &dict);
    }
    bool OneAppendHtml(const Question& q, string* out_html)
    {
        ctemplate::TemplateDictionary dict("test");

        dict.SetValue("number", q.id);
        dict.SetValue("title", q.title);
        dict.SetValue("star", q.level);
        dict.SetValue("desc", q.desc);
        dict.SetValue("pre_code", q.header);

        ctemplate::Template* tp =
            ctemplate::Template::GetTemplate("./template/onequestion.html", ctemplate::DO_NOT_STRIP);
        return tp && tp->Expand(out_html, &dict);
    }
};
} // namespace view
} // namespace oj
} // namespace bear
