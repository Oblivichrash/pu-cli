// SPDX-License-Identifier: GPL-3.0-only
// The first run: the questions a workspace with no agents.json has to answer before a turn
// can be sent, asked in the order a reader can answer them.
//
// It exists because the file it writes is the one thing `pu` cannot guess. A gateway, a host
// and a model are three facts about the reader's account that no default gets right, and the
// catalogue of models behind them is the one thing the reader usually does not know from
// memory -- so the list is fetched and shown rather than typed blind.
//
// Nothing here opens a session. The wizard finishes by writing the file; the command that
// asked for it then runs as it always did, reading the file it just found.

#include "pu/app/cli_setup.hpp"

#include "pu/config/agents.hpp"
#include "pu/config/agent_setup.hpp"
#include "pu/core/base.hpp"
#include "pu/core/beast_http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/platform.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/model/gateway.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace pu::cli {

namespace {

// What the product says about its own model, from the object it sent: the display name and the
// description in the reader's language, when the catalogue states either.
std::string EntryAbout(const model::ModelEntry& entry) {
  if (!entry.raw.is_object()) return "";
  std::string about;
  if (const std::string name = json::ValueOrDefault<std::string>(entry.raw, "name", "");
      !name.empty() && name != entry.id) {
    about = name;
  }
  for (const char* key : {"descriptionZh", "descriptionEn"}) {
    if (const std::string text = json::ValueOrDefault<std::string>(entry.raw, key, ""); !text.empty()) {
      if (!about.empty()) about += " · ";
      about += text;
      break;
    }
  }
  return about;
}

std::string Trimmed(const std::string& text) {
  const std::size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  const std::size_t last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

// One line of the reader's answer, with the default applied when they give none. Prompts go
// to stderr: an answer is the command's output, and a prompt on stdout would be read as part
// of it by a caller that captured the result.
//
// The default is shown in brackets after the question and the answer is read as a plain line:
// <enter> takes it, anything typed replaces it. No value is the reader leaving: nothing was
// typed, or the keyboard said stop. A wizard that took the default there would write a file
// they had just asked it not to write.
std::optional<std::string> Ask(const std::string& question, const std::string& fallback) {
  const auto [got_answer, answer] = platform::ReadLineWithDefault(question, fallback);
  if (!got_answer) return std::nullopt;
  const std::string trimmed = Trimmed(answer);
  return trimmed.empty() ? fallback : trimmed;
}

// The gateway, chosen by number or by name. The list is printed with its numbers because a
// first run has no reason to remember how a gateway spells itself, and a number is one
// keystroke.
std::optional<model::GatewayId> ParseGatewayAnswer(const std::string& answer,
                                                   std::span<const model::Gateway> offered) {
  if (answer.empty()) return std::nullopt;
  bool digits = true;
  for (const char c : answer) {
    if (c < '0' || c > '9') {
      digits = false;
      break;
    }
  }
  if (digits && answer.size() <= 4) {
    const int index = std::stoi(answer);
    if (index >= 1 && static_cast<std::size_t>(index) <= offered.size()) {
      return offered[static_cast<std::size_t>(index) - 1].id;
    }
    return std::nullopt;
  }
  return model::ParseGatewayId(answer);
}

}  // namespace

std::optional<config::SetupChoice> RunSetupWizard(const std::filesystem::path& workspace) {
  // Only offered where there is something to write. A wizard whose answer would be refused at
  // the end is one that collected three facts to throw them away.
  const std::filesystem::path target = workspace / ".pu" / "agents.json";
  std::error_code ec;
  if (std::filesystem::exists(target, ec)) {
    std::cerr << "A configuration is already there: " << target.string() << "\n";
    return std::nullopt;
  }

  std::cerr << "No agents.json here yet. Three questions and this workspace is ready.\n\n";

  // The table is the list, in the order it is written: a gateway added to the table is one
  // the first run offers, and one the wizard leaves out by being written somewhere else is
  // one a reader has to know the name of before they can use it.
  const std::span<const model::Gateway> all = model::Gateways();
  if (all.empty()) {
    std::cerr << "No gateways are built into this binary.\n";
    return std::nullopt;
  }

  std::size_t widest = 0;
  for (const model::Gateway& gateway : all) widest = std::max(widest, gateway.name.size());

  std::cerr << "Which gateway?\n";
  // A product that answers several routes says so beside its name, which is the question this
  // list leads to.
  for (std::size_t i = 0; i < all.size(); ++i) {
    std::cerr << "  " << (i + 1) << ") " << std::left << std::setw(static_cast<int>(widest))
              << all[i].name << std::right;
    if (all[i].routes.size() > 1) {
      std::cerr << "  ";
      for (std::size_t w = 0; w < all[i].routes.size(); ++w) {
        std::cerr << (w == 0 ? "" : ", ") << model::ProtocolName(all[i].routes[w].protocol);
      }
    }
    std::cerr << "\n";
  }
  std::cerr << "\n";

  // Either a number or a name is accepted, and the default is the first gateway's name: it
  // says which one <enter> takes, where a `1` would have described the list by a position
  // the reader then has to look up two lines above. The list is numbered so a number is
  // still one keystroke away.
  const std::optional<std::string> gateway_answer = Ask("Gateway", std::string(all.front().name));
  if (!gateway_answer) return std::nullopt;
  const std::optional<model::GatewayId> chosen =
      ParseGatewayAnswer(*gateway_answer, all);
  if (!chosen) {
    std::cerr << "Not a gateway: " << *gateway_answer << ". One of: " << model::GatewayNames()
              << "\n";
    return std::nullopt;
  }

  config::SetupChoice choice;
  choice.gateway = *chosen;

  // Asked for every product, because any protocol this build speaks may be chosen on any product:
  // a reader pointing a product at a proxy that answers another protocol is not a mistake, and
  // the product's own routes are offered first. The question states a default, so a reader who
  // wants the product's usual protocol presses enter.
  const model::Gateway& row = model::GatewayForId(choice.gateway);
  std::cerr << "Which protocol for " << row.name << "?\n";
  // The product's own routes first, then every other protocol this build speaks, so what the
  // row lists reads as the answer and the rest as the remainder.
  std::vector<model::Protocol> offered;
  for (const model::RouteSpec& variant : row.routes) offered.push_back(variant.protocol);
  for (const std::string_view name : model::ProtocolNames()) {
    const std::optional<model::Protocol> protocol = model::ParseProtocol(name);
    if (!protocol) continue;
    if (std::find(offered.begin(), offered.end(), *protocol) != offered.end()) continue;
    offered.push_back(*protocol);
  }
  for (std::size_t w = 0; w < offered.size(); ++w) {
    std::cerr << "  " << (w + 1) << ") " << model::ProtocolName(offered[w]);
    if (w >= row.routes.size()) std::cerr << "  (this product's row does not list it)";
    // What the choice costs, where it is made: the routes of one product carry different
    // kinds of message.
    switch (model::RouteAttachments(choice.gateway, offered[w])) {
      case model::AttachmentFormat::kMessagesBlocks:
        std::cerr << "  (pictures and documents)";
        break;
      case model::AttachmentFormat::kNone:
        std::cerr << "  (text only)";
        break;
      default:
        std::cerr << "  (pictures, no documents)";
        break;
    }
    std::cerr << "\n";
  }
  const std::optional<std::string> protocol_answer =
      Ask("Protocol", std::string(model::ProtocolName(row.routes.front().protocol)));
  if (!protocol_answer) return std::nullopt;
  const std::optional<model::Protocol> protocol = model::ParseProtocol(*protocol_answer);
  if (!protocol) {
    std::cerr << "Not a protocol: " << *protocol_answer << ". One of: " << model::ProtocolNamesList()
              << "\n";
    return std::nullopt;
  }
  choice.protocol = protocol;

  // Asked with the address the gateway itself would use as its default, so `<enter>` is an
  // answer the reader can see the result of: "blank for the gateway's own" names a value they
  // would have to remember from two questions ago, and a default that has to be remembered is
  // one that gets typed wrong. The default follows the route, since two routes of one product
  // are reached at different addresses.
  const std::optional<std::string> host = Ask("URL", model::DefaultHostFor(choice.gateway, choice.protocol));
  if (!host) return std::nullopt;
  choice.host = *host;
  // Asked for every gateway, because every row names a variable and a reader may set any of
  // them. What differs is the wording: a product that authenticates would have nothing to
  // answer a blank, where a server the reader runs themselves may have been started with a key
  // or without, so the question says the answer may be empty rather than implying it may not.
  const std::string_view env_name = model::ApiKeyEnvFor(choice.gateway);
  const std::string hint = model::GatewayKeyRequired(choice.gateway)
                               ? "API key (or leave blank to read " + std::string(env_name) + ")"
                               : "API key (optional; blank if the server has none, or leave "
                                 "blank to read " +
                                     std::string(env_name) + ")";
  const std::optional<std::string> key = Ask(hint, std::string());
  if (!key) return std::nullopt;
  choice.api_key = *key;

  // The catalogue, read with what has been answered so far. A listing that fails is not fatal:
  // a model whose id the reader knows can still be typed, and a wizard that stopped at the
  // first network error would be unusable on a machine behind a proxy.
  model::Backend probe;
  probe.gateway = choice.gateway;
  probe.protocol = choice.protocol;
  probe.host = choice.host.empty() ? model::DefaultHostFor(choice.gateway, choice.protocol) : choice.host;
  // A blank answer means "use the variable the question named", so the listing asks with that
  // key: a wizard that could not list the catalogue for a key the environment already holds
  // would send the reader back to typing an id they came here to avoid.
  if (!choice.api_key.empty()) {
    probe.api_key = choice.api_key;
  } else {
    probe.api_key = model::ApiKeyFromEnvironment(choice.gateway);
  }

  std::vector<model::ModelEntry> listed;
  try {
    http::BeastHttpClient http;
    listed = llm::ListModels(probe, http);
  } catch (const std::exception& e) {
    std::cerr << "\nCould not list the models: " << e.what() << "\n";
    std::cerr << "Type a model id instead.\n\n";
  }

  if (!listed.empty()) {
    std::cerr << "\nWhat this gateway offers:\n";
    // The number is what the answer is typed as, so the columns beside it have to clear it.
    // Measured against the last index rather than assumed: a catalogue of a hundred and six
    // entries is one more digit than one of ninety-nine.
    const std::size_t number_width = std::to_string(listed.size()).size();
    std::size_t id_width = 0;
    for (const model::ModelEntry& entry : listed) id_width = std::max(id_width, entry.id.size());

    for (std::size_t i = 0; i < listed.size(); ++i) {
      std::cerr << "  " << std::setw(static_cast<int>(number_width)) << (i + 1) << ") "
                << std::left << std::setw(static_cast<int>(id_width)) << listed[i].id
                << std::right << "  ";
      const std::string caps = llm::CapabilityLine(listed[i].caps);
      std::cerr << (caps.empty() ? std::string("(nothing stated)") : caps) << "\n";
      const std::string about = EntryAbout(listed[i]);
      if (!about.empty()) std::cerr << "      " << about << "\n";
    }
    std::cerr << "\n";
  }

  // The model, asked until there is one. Unlike the questions above, this one has no default
  // to fall back on: a turn needs a model, and a guessed id would fail at the first request
  // rather than here. A blank line is therefore not an answer, it is the question again --
  // ending the wizard there would throw away the three answers already given, which is what
  // a reader coming from a failed listing (the case where there is nothing to pick from)
  // is most likely to do.
  //
  // Where the catalogue was listed, a number picks from it and a bare `<enter>` is still
  // blank -- the numbers are on screen, and a default that silently picked the first of
  // thirty models is a choice the reader did not make.
  const std::string question =
      listed.empty() ? std::string("Model id") : std::string("Model (number or id)");
  for (;;) {
    const std::optional<std::string> model_prompt = Ask(question, std::string());
    if (!model_prompt) return std::nullopt;
    const std::string& model_answer = *model_prompt;
    if (Trimmed(model_answer).empty()) {
      std::cerr << "A model is needed: "
                << (listed.empty() ? "type the id your gateway knows it by.\n"
                                   : "type its number, or its id.\n");
      continue;
    }
    bool digits = true;
    for (const char c : model_answer) {
      if (c < '0' || c > '9') {
        digits = false;
        break;
      }
    }
    if (digits && model_answer.size() <= 4) {
      const int index = std::stoi(model_answer);
      if (index >= 1 && static_cast<std::size_t>(index) <= listed.size()) {
        choice.model = listed[static_cast<std::size_t>(index) - 1].id;
        break;
      }
      // A number that names nothing in a list is a slip, not a model id: a model whose id is
      // all digits is not a thing any catalogue here lists, and accepting it would write a
      // file whose first request fails.
      if (!listed.empty()) {
        std::cerr << "No model numbered " << index << "; pick one from the list.\n";
        continue;
      }
    }
    // Not a number, or a number with no list to index: taken as an id, which is what the
    // reader typed and what the file is going to say.
    choice.model = model_answer;
    break;
  }

  try {
    config::ValidateSetupChoice(choice);
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return std::nullopt;
  }

  return choice;
}

}  // namespace pu::cli
