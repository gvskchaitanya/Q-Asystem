#include <iostream>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <thread>
#include <vector>
#include <netinet/in.h>
#include <unistd.h>
#include <cstring>
#include <arpa/inet.h>
#include <mutex>
#include "./utility/Utility.h"
#include "./sentimentAnalyzer/SentimentAnalyzer.h"

#define PORT 8080
#define MAX_CLIENTS 5

std::unordered_map<std::string, std::string> users;
std::mutex users_mutex;

std::vector<std::string> loadData(const std::string& filename) {
    std::vector<std::string> lines;
    std::ifstream file(filename);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

// Helper to save lines to file
void saveData(const std::string& filename, const std::vector<std::string>& lines) {
    std::ofstream file(filename);
    for (const auto& line : lines) {
        file << line << "\n";
    }
}

void handleClient(int clientSocket, const struct sockaddr_in& clientAddress) {
    char buffer[4096] = {0};
    int bytesRead = read(clientSocket, buffer, 4096);

    //meainingful error handling
    char clientIP[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &(clientAddress.sin_addr), clientIP, INET_ADDRSTRLEN);
    
    std::cout << "Connection from: " << clientIP << ":" 
              << ntohs(clientAddress.sin_port) << std::endl;

    if (bytesRead <= 0) {
        close(clientSocket);
        return;
    }

    std::string command(buffer);
    std::istringstream iss(command);
    std::string action, username, password, questionID, answerID, keyword;
    std::string questionText, answerText;

    iss >> action >> username;

    std::string response;
    std::lock_guard<std::mutex> lock(users_mutex);

    if (action == "REGISTER") {
        iss >> password;
        if (users.find(username) != users.end()) {
            response = "Registration failed: Username exists";
        } else {
            std::ofstream userFile("data/users.txt", std::ios::app);
            if (userFile) {
                userFile << username << " " << password << "\n";
                users[username] = password;
                response = "Registration successful";
            } else {
                response = "Registration failed: File error";
            }
        }
    } 
    else if (action == "LOGIN") {
        iss >> password;
        auto it = users.find(username);
        if (it != users.end() && it->second == password) {
            response = "Login successful";
        } else {
            response = "Login failed: Invalid credentials";
        }
    }
    else if (action == "ASK_QUESTION") {
        std::getline(iss >> std::ws, questionText);
        std::vector<std::string> questions = loadData("data/questions.txt");
        int nextID = questions.empty() ? 1 : std::stoi(questions.back().substr(0, questions.back().find(' '))) + 1;
        
        // Save question
        std::string questionLine = std::to_string(nextID) + " " + username + " " + questionText;
        questions.push_back(questionLine);
        saveData("data/questions.txt", questions);
    
        // Update search index
        std::vector<std::string> tokens = Utility::indexTokens(questionText);
        std::ofstream indexFile("data/index.txt", std::ios::app);
        for (const auto& token : tokens) {
            indexFile << nextID << " " << token << "\n";
        }
    
        response = "Question posted successfully with ID: " + std::to_string(nextID);
    }
    else if (action == "ANSWER_QUESTION") {
        std::string answerUser, questionID;
        iss >> answerUser >> questionID; // Correct order: username first, then questionID
        std::string answerText;
        std::getline(iss >> std::ws, answerText); // Rest is answer text
    
        if (answerText.empty()) {
            response = "Answer cannot be empty";
        } else {
            // Load existing answers
            std::vector<std::string> answers = loadData("data/answers.txt");
            int nextID = answers.empty() ? 1 : std::stoi(answers.back().substr(0, answers.back().find(' '))) + 1;
    
            // Analyze sentiment
            std::string sentiment = SentimentAnalyzer::analyzeSentiment(answerText);
    
            // Save in correct format: answerID questionID username answerText [sentiment]
            std::ofstream file("data/answers.txt", std::ios::app);
            if (file) {
                file << nextID << " " << questionID << " " << answerUser << " " 
                     << answerText << " [" << sentiment << "]\n"; // Correct parameter order
                response = "Answer posted successfully with ID: " + std::to_string(nextID);
            } else {
                response = "Failed to save answer";
            }
        }
    }
    
    
    else if (action == "DELETE_QUESTION") {
        iss >> questionID;
        std::vector<std::string> questions = loadData("data/questions.txt");
        std::vector<std::string> updatedQuestions;
        for (const auto& q : questions) {
            std::istringstream qss(q);
            std::string id, user;
            qss >> id >> user;
            if (id != questionID || user != username) updatedQuestions.push_back(q);
        }
        saveData("data/questions.txt", updatedQuestions);
        response = "Question deleted successfully";
    }
    else if (action == "DELETE_ANSWER") {
        iss >> answerID;
        std::vector<std::string> answers = loadData("data/answers.txt");
        std::vector<std::string> updatedAnswers;
        for (const auto& a : answers) {
            std::istringstream ass(a);
            std::string id, qid, user;
            ass >> id >> qid >> user;
            if (id != answerID || user != username) updatedAnswers.push_back(a);
        }
        saveData("data/answers.txt", updatedAnswers);
        response = "Answer deleted successfully";
    }
    else if (action == "SEARCH_QUESTIONS") {
        std::getline(iss >> std::ws, keyword);
        std::vector<std::string> terms = Utility::indexTokens(keyword);
        std::vector<std::string> questions = loadData("data/questions.txt");
        
        // Load search index
        std::unordered_map<int, std::vector<std::string>> index;
        std::ifstream indexFile("data/index.txt");
        std::string line;
        while (std::getline(indexFile, line)) {
            std::istringstream iss(line);
            int id;
            std::string token;
            iss >> id >> token;
            index[id].push_back(token);
        }
    
        // Find matching questions
        std::string results;
        for (const auto& q : questions) {
            std::istringstream qss(q);
            int id;
            qss >> id;
            
            bool allTermsFound = true;
            for (const auto& term : terms) {
                if (std::find(index[id].begin(), index[id].end(), term) == index[id].end()) {
                    allTermsFound = false;
                    break;
                }
            }
            
            if (allTermsFound && !terms.empty()) {
                results += q + "\n";
            }
        }
        
        response = results.empty() ? "No matches found" : results;
    }
    else if (action == "VOTE_ANSWER") {
        std::string voteUser, answerID;
        int voteVal;
        iss >> voteUser >> answerID >> voteVal;  // voteVal should be 1 or -1

        std::vector<std::string> votesData = loadData("data/votes.txt");
        bool alreadyVoted = false;
        for (const auto& v : votesData) {
            std::istringstream viss(v);
            std::string vAnswerID, vUser;
            int vVote;
            viss >> vAnswerID >> vUser >> vVote;
            if (vAnswerID == answerID && vUser == voteUser) {
                alreadyVoted = true;
                break;
            }
        }

        // Check if user already voted, then if not:
        if (!alreadyVoted) {
            std::ofstream file("data/votes.txt", std::ios::app);
            if (file) {
                file << answerID << " " << voteUser << " " << voteVal << "\n";  // voteVal is 1 or -1
                response = "Vote recorded successfully";
            } else {
                response = "Failed to record vote";
            }
        }
    }
    else if (action == "GET_QUESTIONS") {
        std::vector<std::string> questions = loadData("data/questions.txt");
        if (questions.empty()) {
            response = "NO_QUESTIONS";
        } else {
            std::ostringstream oss;
            for (const auto& q : questions) {
                oss << q << "\n";
            }
            response = oss.str();
        }
    }
    else if (action == "GET_ANSWERS") {
        iss >> questionID;
        std::vector<std::string> answers = loadData("data/answers.txt");
        std::ostringstream oss;
        bool found = false;
        for (const auto& a : answers) {
            std::istringstream aiss(a);
            std::string answerID, qID, user;
            aiss >> answerID >> qID >> user;
            std::string text;
            std::getline(aiss, text);
            // Trim leading spaces from text
            text.erase(0, text.find_first_not_of(' '));
    
            if (qID == questionID) {
                found = true;
                // Extract sentiment if present
                std::string sentiment = "Neutral";
                size_t pos = text.rfind(" [");
                if (pos != std::string::npos && text.back() == ']') {
                    sentiment = text.substr(pos + 2, text.size() - pos - 3);
                    text = text.substr(0, pos);
                    text.erase(text.find_last_not_of(' ') + 1); // trim trailing spaces
                }
                oss << answerID << " " << user << " " << sentiment << " " << text << "\n";
            }
        }
        response = found ? oss.str() : "NO_ANSWERS";
    }
    
    else if (action == "GET_VOTES") {
        std::string answerID;
        iss >> answerID;
        std::vector<std::string> votesData = loadData("data/votes.txt");
        int totalVotes = 0;
        for (const auto& v : votesData) {
            std::istringstream viss(v);
            std::string vAnswerID, vUser;
            int voteVal;
            viss >> vAnswerID >> vUser >> voteVal;
            if (vAnswerID == answerID) totalVotes += voteVal;
        }
        response = std::to_string(totalVotes);
    }
    else if (action == "CHECK_VOTED") {
        std::string answerID, checkUser;
        iss >> answerID >> checkUser;
        std::vector<std::string> votesData = loadData("data/votes.txt");
        bool voted = false;
        for (const auto& v : votesData) {
            std::istringstream viss(v);
            std::string vAnswerID, vUser;
            int voteVal;
            viss >> vAnswerID >> vUser >> voteVal;
            if (vAnswerID == answerID && vUser == checkUser) {
                voted = true;
                break;
            }
        }
        response = voted ? "VOTED" : "NOT_VOTED";
    }
    else {
        response = "Invalid command";
    }

    send(clientSocket, response.c_str(), response.size(), 0);
    close(clientSocket);
}

int main() {
    // Load existing users
    std::ifstream userFile("data/users.txt");
    std::string line;
    while (std::getline(userFile, line)) {
        size_t space = line.find(' ');
        if (space != std::string::npos) {
            users[line.substr(0, space)] = line.substr(space + 1);
        }
    }

    int serverSocket = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in serverAddress{};
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_addr.s_addr = INADDR_ANY;
    serverAddress.sin_port = htons(PORT);

    bind(serverSocket, (struct sockaddr*)&serverAddress, sizeof(serverAddress));
    listen(serverSocket, MAX_CLIENTS);
    std::cout << "Server running on port " << PORT << "\n";

    while (true) {
        sockaddr_in clientAddress{};
        socklen_t clientLen = sizeof(clientAddress);
        int clientSocket = accept(serverSocket, (struct sockaddr*)&clientAddress, &clientLen);
        std::thread(handleClient, clientSocket, clientAddress).detach();
    }

    close(serverSocket);
    return 0;
}
