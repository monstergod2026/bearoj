#pragma once
#include "../comm/log.h"
#include "../comm/util.h"
#include "oj_question.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
namespace bear
{
namespace oj
{
namespace model
{
using namespace bear::oj::util;
using namespace bear::oj::logging;
using std::string;
using std::vector;
const std::string kQuestionList = "./question/question.list";
const std::string kQuestionPath = "./question/";
class Model
{
public:
    Model()
    {
        if (!QuestionsCreate(kQuestionList))
        {
            throw std::runtime_error("题库加载失败");
        }
    }
    bool QuestionsCreate(const std::string list)
    {
        std::ifstream in(list);
        if (!in.is_open())
        {
            BEAR_OJ_LOG(error) << "打开题目清单失败" << std::endl;
            return false;
        }
        string message;
        while (getline(in, message))
        {
            vector<string> token;
            StringUtil::StringSplit(message, &token, " ");
            if (token.size() != 5)
            {
                continue;
            }
            struct Question q;

            q.id = token[0];
            q.title = token[1];
            q.level = token[2];
            q.cpu_limit = atoi(token[3].c_str());
            q.mem_limit = atoi(token[4].c_str());
            string path = kQuestionPath + q.id;
            path += "/";
            FileUtil::ReadFile(path + "desc.txt", &(q.desc), true);
            FileUtil::ReadFile(path + "header.cpp", &(q.header), true);
            FileUtil::ReadFile(path + "tail.cpp", &(q.tail), true);
            questions_.insert({q.id, q});
        }
        BEAR_OJ_LOG(info) << "题库加载成功" << std::endl;
        return true;
    }
    ~Model() {}
    bool GetAllQuestions(vector<Question>* v)
    {
        if (questions_.empty())
        {
            BEAR_OJ_LOG(error) << "题目为空" << std::endl;
            return false;
        }
        for (const auto& e : questions_)
        {
            v->push_back(e.second);
        }
        BEAR_OJ_LOG(info) << "已获取所有题目" << std::endl;
        return true;
    }
    bool GetQuestionById(string id, struct Question* ques)
    {
        auto it = questions_.find(id);
        if (it == questions_.end())
        {
            BEAR_OJ_LOG(error) << "该题目不存在" << std::endl;
            return false;
        }
        // BEAR_OJ_LOG(info) << "已获取对应题目" << std::endl;
        *ques = it->second;
        return true;
    }
    bool GetAnswer() { return true; }

private:
    std::unordered_map<std::string, Question> questions_;
};
} // namespace model
} // namespace oj
} // namespace bear
