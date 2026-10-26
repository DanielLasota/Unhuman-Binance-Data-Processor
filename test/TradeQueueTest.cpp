#include "core/TradeQueue.hpp"
#include "test/QueueTestSupport.hpp"

class TestTradeQueue {
public:
  static void test_given_pretty_msg_when_formatting_then_msg_is_binance_format() {
    std::string prettyTestMsg = "            \n"
                                "            {\n"
                                "                \"stream\": \"trxusdt@depth@100ms\",\n"
                                "                \"data\": {\n"
                                "                    \"e\": \"depthUpdate\",\n"
                                "                    \"E\": 1720337869317,\n"
                                "                    \"s\": \"TRXUSDT\",\n"
                                "                    \"U\": 4609985365,\n"
                                "                    \"u\": 4609985365,\n"
                                "                    \"b\": [\n"
                                "                        [\n"
                                "                            \"0.12984000\",\n"
                                "                            \"123840.00000000\"\n"
                                "                        ]\n"
                                "                    ],\n"
                                "                    \"a\": [\n"
                                "                    ]\n"
                                "                }\n"
                                "            }\n"
                                "        ";
    auto binanceFormatMsg = formatPrettyMsgToBinanceStrFormat(prettyTestMsg);
    assert((binanceFormatMsg == "{\"stream\":\"trxusdt@depth@100ms\",\"data\":{\"e\":\"depthUpdate\",\"E\":1720337869317,\"s\":\"TRXUSDT\",\"U\":4609985365,\"u\":4609985365,\"b\":[[\"0.12984000\",\"123840.00000000\"]],\"a\":[]}}"));
  }

  static void test_given_adding_receive_ts_fields_to_binance_msg_then_final_message_is_correct() {
    std::string prettyMessageFromSampleTest = "            \n"
                                              "            {\n"
                                              "                \"stream\": \"trxusdt@depth@100ms\",\n"
                                              "                \"data\": {\n"
                                              "                    \"e\": \"depthUpdate\",\n"
                                              "                    \"E\": 1720337869317,\n"
                                              "                    \"s\": \"TRXUSDT\",\n"
                                              "                    \"U\": 4609985365,\n"
                                              "                    \"u\": 4609985365,\n"
                                              "                    \"b\": [\n"
                                              "                        [\n"
                                              "                            \"0.12984000\",\n"
                                              "                            \"123840.00000000\"\n"
                                              "                        ]\n"
                                              "                    ],\n"
                                              "                    \"a\": [\n"
                                              "                    ]\n"
                                              "                }\n"
                                              "            }\n"
                                              "        ";
    auto binanceFormatMessage = formatPrettyMsgToBinanceStrFormat(prettyMessageFromSampleTest);
    auto mockedTimestamp = 2115;
    assert((addFieldToJson(binanceFormatMessage, "_E", mockedTimestamp) == "{\"stream\":\"trxusdt@depth@100ms\",\"data\":{\"e\":\"depthUpdate\",\"E\":1720337869317,\"s\":\"TRXUSDT\",\"U\":4609985365,\"u\":4609985365,\"b\":[[\"0.12984000\",\"123840.00000000\"]],\"a\":[]},\"_E\":2115}"));
  }

  static void test_given_too_many_difference_depth_queue_instances_exists_when_creating_new_then_exception_is_thrown() {
    auto x = TradeQueue(Market::Spot, 3);
    auto y = TradeQueue(Market::UsdMFutures, 3);
    auto z = TradeQueue(Market::CoinMFutures, 3);
    {
      bool thrown = false;
      try {
        TradeQueue(Market::Spot, 3);
      } catch (const ClassInstancesAmountLimitException &) {
        thrown = true;
      }
      assert(thrown);
    }
    x.close();
    y.close();
    z.close();
    TradeQueue::clearInstances();
  }

  static void test_given_checking_amount_of_instances_when_get_instance_count_invocation_then_amount_is_correct() {
    auto instanceCount = TradeQueue::getInstanceCount();
    assert((instanceCount == 0));
    auto x = TradeQueue(Market::Spot, 3);
    auto y = TradeQueue(Market::UsdMFutures, 3);
    auto z = TradeQueue(Market::CoinMFutures, 3);
    assert((TradeQueue::getInstanceCount() == 3));
    x.close();
    y.close();
    z.close();
    TradeQueue::clearInstances();
  }

  static void test_given_instances_amount_counter_reset_when_clear_instances_method_invocation_then_amount_is_zero() {
    auto x = TradeQueue(Market::Spot, 3);
    auto y = TradeQueue(Market::UsdMFutures, 3);
    auto z = TradeQueue(Market::CoinMFutures, 3);
    TradeQueue::clearInstances();
    assert((TradeQueue::getInstanceCount() == 0));
    x.close();
    y.close();
    z.close();
    TradeQueue::clearInstances();
  }

  static void test_given_global_queue_when_initializing_trade_queue_then_srb_is_set_to_global_queue() {
    auto globalQueue = std::queue<std::string>{};
    auto tq = TradeQueue(Market::Spot, 3, &globalQueue);
    assert((tq.srb == &globalQueue));
    TradeQueue::clearInstances();
  }

  static void test_given_trade_message_and_global_queue_when_putting_message_then_message_is_added_to_local_queue() {
    auto globalQueue = std::queue<std::string>{};
    auto tq = TradeQueue(Market::Spot, 3, &globalQueue);
    auto clientId = false;
    tq.acceptedCid = clientId;
    auto msg = formatPrettyMsgToBinanceStrFormat("\n"
                                                 "        {\n"
                                                 "            \"e\": \"trade\",\n"
                                                 "            \"E\": 123456789,\n"
                                                 "            \"s\": \"BTCUSDT\",\n"
                                                 "            \"t\": 12345,\n"
                                                 "            \"p\": \"50000.00\",\n"
                                                 "            \"q\": \"0.1\",\n"
                                                 "            \"b\": 88,\n"
                                                 "            \"a\": 50,\n"
                                                 "            \"T\": 123456789,\n"
                                                 "            \"m\": true,\n"
                                                 "            \"M\": true\n"
                                                 "        }\n"
                                                 "        ");
    auto testTs = 1234567890;
    tq.put(msg, testTs, clientId);
    assert((!tq.empty()));
    assert((globalQueue.empty()));
    auto msgFromQ = tq.getNowait();
    assert((msgFromQ == addFieldToJson(msg, "_E", testTs)));
    TradeQueue::clearInstances();
  }

  static void test_given_trade_messages_and_global_queue_when_using_queue_operations_then_operations_reflect_local_queue_state() {
    auto globalQueue = std::queue<std::string>{};
    auto tq = TradeQueue(Market::Spot, 3, &globalQueue);
    auto clientId = false;
    tq.acceptedCid = clientId;
    auto msg = formatPrettyMsgToBinanceStrFormat("\n"
                                                 "        {\n"
                                                 "            \"e\": \"trade\",\n"
                                                 "            \"E\": 123456789,\n"
                                                 "            \"s\": \"ETHUSDT\",\n"
                                                 "            \"t\": 12346,\n"
                                                 "            \"p\": \"4000.00\",\n"
                                                 "            \"q\": \"0.5\",\n"
                                                 "            \"b\": 89,\n"
                                                 "            \"a\": 51,\n"
                                                 "            \"T\": 123456789,\n"
                                                 "            \"m\": false,\n"
                                                 "            \"M\": true\n"
                                                 "        }\n"
                                                 "        ");
    auto timestampOfReceive = 1234567890;
    tq.put(msg, timestampOfReceive, clientId);
    assert((tq.qsize() == 1));
    assert((!tq.empty()));
    auto queuedMessage = tq.getNowait();
    assert((queuedMessage == addFieldToJson(msg, "_E", timestampOfReceive)));
    assert((tq.empty()));
    TradeQueue::clearInstances();
  }

  static void test_given_empty_local_queue_when_checking_queue_then_empty_and_get_nowait_raises_exception() {
    auto globalQueue = std::queue<std::string>{};
    auto tq = TradeQueue(Market::Spot, 3, &globalQueue);
    assert((tq.empty()));
    {
      bool thrown = false;
      try {
        tq.getNowait();
      } catch (const std::out_of_range &) {
        thrown = true;
      }
      assert(thrown);
    }
    TradeQueue::clearInstances();
  }

  static void test_given_putting_message_when_putting_message_of_currently_accepted_stream_id_then_message_is_being_added_to_the_queue() {
    [[maybe_unused]] auto cfg = std::string("{\"instruments\":{\"spot\":[\"DOTUSDT\",\"ADAUSDT\",\"TRXUSDT\"]},\"file_duration_seconds\":30,\"snapshot_fetcher_interval_seconds\":30,\"websocket_life_time_seconds\":30,\"save_to_json\":true,\"save_to_zip\":false,\"send_zip_to_blob\":false}");
    auto tq = TradeQueue(Market::Spot, 3);
    auto clientId = false;
    tq.acceptedCid = clientId;
    auto testTs = 2115;
    auto msg1 = formatPrettyMsgToBinanceStrFormat("\n"
                                                  "            {\n"
                                                  "              \"stream\": \"adausdt@trade\",\n"
                                                  "              \"data\": {\n"
                                                  "                \"e\": \"trade\",\n"
                                                  "                \"E\": 1726688099009,\n"
                                                  "                \"s\": \"ADAUSDT\",\n"
                                                  "                \"t\": 506142454,\n"
                                                  "                \"p\": \"0.33570000\",\n"
                                                  "                \"q\": \"15.70000000\",\n"
                                                  "                \"T\": 1726688099008,\n"
                                                  "                \"m\": false,\n"
                                                  "                \"M\": true\n"
                                                  "              }\n"
                                                  "            }            \n"
                                                  "            ");
    tq.put(msg1, testTs, clientId);
    auto tqContent = std::vector<std::string>{};
    while (tq.qsize() > 0) {
      tqContent.push_back(tq.getNowait());
    }
    assert((std::ranges::contains(tqContent, addFieldToJson(msg1, "_E", testTs))));
    assert((tqContent.size() == 1));
    tq.close();
    TradeQueue::clearInstances();
  }

  static void test_given_put_msg_from_no_longer_accepted_client_id_when_put_then_msg_is_not_added_to_the_queue() {
    [[maybe_unused]] auto cfg = std::string("{\"instruments\":{\"spot\":[\"DOTUSDT\",\"ADAUSDT\",\"TRXUSDT\"]},\"file_duration_seconds\":30,\"snapshot_fetcher_interval_seconds\":30,\"websocket_life_time_seconds\":30,\"save_to_json\":true,\"save_to_zip\":false,\"send_zip_to_blob\":false}");
    auto tq = TradeQueue(Market::Spot, 3);
    tq.setSwitchingWsMode();
    auto oldClientId = false;
    auto newClientId = true;
    auto testTs = 2115;
    tq.acceptedCid = oldClientId;
    auto oldListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage4 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100727,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage4 = formatPrettyMsgToBinanceStrFormat("\n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100728,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    tq.put(oldListenerMessage1, 2115, oldClientId);
    tq.put(oldListenerMessage2, 2115, oldClientId);
    tq.put(newListenerMessage1, 2115, newClientId);
    tq.put(newListenerMessage2, 2115, newClientId);
    tq.put(oldListenerMessage3, 2115, oldClientId);
    tq.put(newListenerMessage3, 2115, newClientId);
    tq.put(oldListenerMessage4, 2115, oldClientId);
    tq.put(newListenerMessage4, 2115, newClientId);
    assert((tq.acceptedCid == newClientId));
    auto tqContent = std::vector<std::string>{};
    while (tq.qsize() > 0) {
      tqContent.push_back(tq.getNowait());
    }
    auto expectedTqContent = std::vector<std::string>{addFieldToJson(oldListenerMessage1, "_E", testTs), addFieldToJson(oldListenerMessage2, "_E", testTs), addFieldToJson(oldListenerMessage3, "_E", testTs), addFieldToJson(newListenerMessage4, "_E", testTs)};
    assert((tqContent == expectedTqContent));
    tq.close();
    TradeQueue::clearInstances();
  }

  static void test_given_getting_message_signs_whilst_putting_message_when_get_message_signs_then_signs_are_returned_correctly() {
    auto msg = formatPrettyMsgToBinanceStrFormat("            \n"
                                                 "        {\n"
                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                 "          \"data\": {\n"
                                                 "            \"e\": \"trade\",\n"
                                                 "            \"E\": 1726688099009,\n"
                                                 "            \"s\": \"ADAUSDT\",\n"
                                                 "            \"t\": 506142454,\n"
                                                 "            \"p\": \"0.33570000\",\n"
                                                 "            \"q\": \"15.70000000\",\n"
                                                 "            \"T\": 1726688099008,\n"
                                                 "            \"m\": false,\n"
                                                 "            \"M\": true\n"
                                                 "          }\n"
                                                 "        }\n"
                                                 "        ");
    assert((TradeQueue::SwitchingWsStrategy::getMsgSigns(msg) == "\"s\":\"ADAUSDT\",\"t\":506142454"));
  }

  static void test_given_getting_messages_when_get_nowait_then_qsize_is_zero_and_got_list_is_ok() {
    [[maybe_unused]] auto cfg = std::string("{\"instruments\":{\"spot\":[\"DOTUSDT\",\"ADAUSDT\",\"TRXUSDT\"]},\"file_duration_seconds\":30,\"snapshot_fetcher_interval_seconds\":30,\"websocket_life_time_seconds\":30,\"save_to_json\":true,\"save_to_zip\":false,\"send_zip_to_blob\":false}");
    auto tq = TradeQueue(Market::Spot, 3);
    tq.setSwitchingWsMode();
    auto oldStreamListenerId = false;
    auto newStreamListenerId = true;
    auto testTs = 2115;
    tq.acceptedCid = oldStreamListenerId;
    auto oldListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage4 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100727,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage4 = formatPrettyMsgToBinanceStrFormat("\n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100728,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    tq.put(oldListenerMessage1, 2115, oldStreamListenerId);
    tq.put(oldListenerMessage2, 2115, oldStreamListenerId);
    tq.put(newListenerMessage1, 2115, newStreamListenerId);
    tq.put(newListenerMessage2, 2115, newStreamListenerId);
    tq.put(oldListenerMessage3, 2115, oldStreamListenerId);
    tq.put(newListenerMessage3, 2115, newStreamListenerId);
    tq.put(oldListenerMessage4, 2115, oldStreamListenerId);
    tq.put(newListenerMessage4, 2115, newStreamListenerId);
    assert((tq.acceptedCid == newStreamListenerId));
    auto tradeQueueContentList = std::vector<std::string>{};
    while (tq.qsize() > 0) {
      tradeQueueContentList.push_back(tq.getNowait());
    }
    assert((tq.qsize() == 0));
    auto expectedTq = std::vector<std::string>{addFieldToJson(oldListenerMessage1, "_E", testTs), addFieldToJson(oldListenerMessage2, "_E", testTs), addFieldToJson(oldListenerMessage3, "_E", testTs), addFieldToJson(newListenerMessage4, "_E", testTs)};
    assert((tradeQueueContentList == expectedTq));
    tq.close();
    TradeQueue::clearInstances();
  }

  static void test_given_getting_from_queue_when_get_nowait_then_last_element_is_returned() {
    [[maybe_unused]] auto cfg = std::string("{\"instruments\":{\"spot\":[\"DOTUSDT\",\"ADAUSDT\",\"TRXUSDT\"]},\"file_duration_seconds\":30,\"snapshot_fetcher_interval_seconds\":30,\"websocket_life_time_seconds\":30,\"save_to_json\":true,\"save_to_zip\":false,\"send_zip_to_blob\":false}");
    auto tq = TradeQueue(Market::Spot, 3);
    tq.setSwitchingWsMode();
    auto oldClientId = false;
    auto newClientId = true;
    auto testTs = 2115;
    tq.acceptedCid = oldClientId;
    auto oldListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage4 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100727,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage4 = formatPrettyMsgToBinanceStrFormat("\n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100728,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    tq.put(oldListenerMessage1, testTs, oldClientId);
    tq.put(oldListenerMessage2, testTs, oldClientId);
    tq.put(newListenerMessage1, testTs, newClientId);
    tq.put(newListenerMessage2, testTs, newClientId);
    tq.put(oldListenerMessage3, testTs, oldClientId);
    tq.put(newListenerMessage3, testTs, newClientId);
    tq.put(oldListenerMessage4, testTs, oldClientId);
    tq.put(newListenerMessage4, testTs, newClientId);
    tq.put(oldListenerMessage4, testTs, oldClientId);
    tq.put(newListenerMessage4, testTs, newClientId);
    assert((tq.acceptedCid == newClientId));
    auto expectedFirstTrade = tq.getNowait();
    assert((expectedFirstTrade == addFieldToJson(oldListenerMessage1, "_E", testTs)));
    tq.close();
    TradeQueue::clearInstances();
  }

  static void test_getting_with_no_wait_from_queue_when_method_invocation_then_last_element_is_returned() {
    [[maybe_unused]] auto cfg = std::string("{\"instruments\":{\"spot\":[\"DOTUSDT\",\"ADAUSDT\",\"TRXUSDT\"]},\"file_duration_seconds\":30,\"snapshot_fetcher_interval_seconds\":30,\"websocket_life_time_seconds\":30,\"save_to_json\":true,\"save_to_zip\":false,\"send_zip_to_blob\":false}");
    auto tq = TradeQueue(Market::Spot, 3);
    tq.setSwitchingWsMode();
    auto oldClientId = false;
    auto newClientId = true;
    auto testTs = 2115;
    tq.acceptedCid = oldClientId;
    auto oldListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage4 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100727,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage4 = formatPrettyMsgToBinanceStrFormat("\n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100728,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    tq.put(oldListenerMessage1, testTs, oldClientId);
    tq.put(oldListenerMessage1, testTs, oldClientId);
    tq.put(oldListenerMessage2, testTs, oldClientId);
    tq.put(newListenerMessage1, testTs, newClientId);
    tq.put(newListenerMessage2, testTs, newClientId);
    tq.put(oldListenerMessage3, testTs, oldClientId);
    tq.put(newListenerMessage3, testTs, newClientId);
    tq.put(oldListenerMessage4, testTs, oldClientId);
    tq.put(newListenerMessage4, testTs, newClientId);
    assert((tq.acceptedCid == newClientId));
    auto expectedFirstTrade = tq.get();
    assert((expectedFirstTrade == addFieldToJson(oldListenerMessage1, "_E", testTs)));
    tq.close();
    TradeQueue::clearInstances();
  }

  static void test_given_clearing_difference_depth_queue_when_invocation_then_qsize_equals_zero() {
    [[maybe_unused]] auto cfg = std::string("{\"instruments\":{\"spot\":[\"DOTUSDT\",\"ADAUSDT\",\"TRXUSDT\"]},\"file_duration_seconds\":30,\"snapshot_fetcher_interval_seconds\":30,\"websocket_life_time_seconds\":30,\"save_to_json\":true,\"save_to_zip\":false,\"send_zip_to_blob\":false}");
    auto tq = TradeQueue(Market::Spot, 3);
    tq.setSwitchingWsMode();
    auto oldStreamListenerId = false;
    auto newStreamListenerId = true;
    auto mockedTimestampOfReceive = 2115;
    tq.acceptedCid = oldStreamListenerId;
    auto oldListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage4 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100727,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage4 = formatPrettyMsgToBinanceStrFormat("\n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100728,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    tq.put(oldListenerMessage1, mockedTimestampOfReceive, oldStreamListenerId);
    tq.put(oldListenerMessage2, mockedTimestampOfReceive, oldStreamListenerId);
    tq.put(newListenerMessage1, mockedTimestampOfReceive, newStreamListenerId);
    tq.put(newListenerMessage2, mockedTimestampOfReceive, newStreamListenerId);
    tq.put(oldListenerMessage3, mockedTimestampOfReceive, oldStreamListenerId);
    tq.put(newListenerMessage3, mockedTimestampOfReceive, newStreamListenerId);
    tq.put(oldListenerMessage4, mockedTimestampOfReceive, oldStreamListenerId);
    tq.put(newListenerMessage4, mockedTimestampOfReceive, newStreamListenerId);
    assert((tq.acceptedCid == newStreamListenerId));
    tq.clear();
    assert((tq.qsize() == 0));
    tq.close();
    TradeQueue::clearInstances();
  }

  static void test_given_checking_empty_when_method_invocation_then_result_is_ok() {
    [[maybe_unused]] auto cfg = std::string("{\"instruments\":{\"spot\":[\"DOTUSDT\",\"ADAUSDT\",\"TRXUSDT\"]},\"file_duration_seconds\":30,\"snapshot_fetcher_interval_seconds\":30,\"websocket_life_time_seconds\":30,\"save_to_json\":true,\"save_to_zip\":false,\"send_zip_to_blob\":false}");
    auto tq = TradeQueue(Market::Spot, 3);
    tq.setSwitchingWsMode();
    auto oldClientId = false;
    auto newClientId = true;
    auto testTs = 2115;
    tq.acceptedCid = oldClientId;
    auto oldListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage4 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100727,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage4 = formatPrettyMsgToBinanceStrFormat("\n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100728,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    tq.put(oldListenerMessage1, testTs, oldClientId);
    tq.put(oldListenerMessage2, testTs, oldClientId);
    tq.put(newListenerMessage1, testTs, newClientId);
    tq.put(newListenerMessage2, testTs, newClientId);
    tq.put(oldListenerMessage3, testTs, oldClientId);
    tq.put(newListenerMessage3, testTs, newClientId);
    tq.put(oldListenerMessage4, testTs, oldClientId);
    tq.put(newListenerMessage4, testTs, newClientId);
    assert((tq.acceptedCid == newClientId));
    assert((!tq.empty()));
    tq.clear();
    assert((tq.qsize() == 0));
    assert((tq.empty() == true));
    tq.close();
    TradeQueue::clearInstances();
  }

  static void test_checking_size_when_method_invocation_then_result_is_ok() {
    [[maybe_unused]] auto cfg = std::string("{\"instruments\":{\"spot\":[\"DOTUSDT\",\"ADAUSDT\",\"TRXUSDT\"]},\"file_duration_seconds\":30,\"snapshot_fetcher_interval_seconds\":30,\"websocket_life_time_seconds\":30,\"save_to_json\":true,\"save_to_zip\":false,\"send_zip_to_blob\":false}");
    auto tq = TradeQueue(Market::Spot, 3);
    tq.setSwitchingWsMode();
    auto oldClientId = false;
    auto newClientId = true;
    auto testTq = 2115;
    tq.acceptedCid = oldClientId;
    auto oldListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage1 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142454,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage2 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"adausdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688099009,\n"
                                                                 "            \"s\": \"ADAUSDT\",\n"
                                                                 "            \"t\": 506142455,\n"
                                                                 "            \"p\": \"0.33570000\",\n"
                                                                 "            \"q\": \"15.70000000\",\n"
                                                                 "            \"T\": 1726688099008,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage3 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"dotusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100060,\n"
                                                                 "            \"s\": \"DOTUSDT\",\n"
                                                                 "            \"t\": 366582616,\n"
                                                                 "            \"p\": \"4.06600000\",\n"
                                                                 "            \"q\": \"106.87000000\",\n"
                                                                 "            \"T\": 1726688100060,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto oldListenerMessage4 = formatPrettyMsgToBinanceStrFormat("            \n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100727,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    auto newListenerMessage4 = formatPrettyMsgToBinanceStrFormat("\n"
                                                                 "        {\n"
                                                                 "          \"stream\": \"trxusdt@trade\",\n"
                                                                 "          \"data\": {\n"
                                                                 "            \"e\": \"trade\",\n"
                                                                 "            \"E\": 1726688100728,\n"
                                                                 "            \"s\": \"TRXUSDT\",\n"
                                                                 "            \"t\": 295482474,\n"
                                                                 "            \"p\": \"0.14920000\",\n"
                                                                 "            \"q\": \"128.00000000\",\n"
                                                                 "            \"T\": 1726688100727,\n"
                                                                 "            \"m\": false,\n"
                                                                 "            \"M\": true\n"
                                                                 "          }\n"
                                                                 "        }\n"
                                                                 "        ");
    tq.put(oldListenerMessage1, testTq, oldClientId);
    tq.put(oldListenerMessage2, testTq, oldClientId);
    tq.put(newListenerMessage1, testTq, newClientId);
    tq.put(newListenerMessage2, testTq, newClientId);
    tq.put(oldListenerMessage3, testTq, oldClientId);
    tq.put(newListenerMessage3, testTq, newClientId);
    tq.put(oldListenerMessage4, testTq, oldClientId);
    tq.put(newListenerMessage4, testTq, newClientId);
    assert((tq.acceptedCid == newClientId));
    assert((tq.qsize() > 0));
    assert((!tq.empty()));
    tq.clear();
    assert((tq.qsize() == 0));
    tq.close();
    TradeQueue::clearInstances();
  }
};

int main(
  int argc,
  char **argv
) {
  const QueueTestCase tests[] = {
    {"test_given_pretty_msg_when_formatting_then_msg_is_binance_format", &TestTradeQueue::test_given_pretty_msg_when_formatting_then_msg_is_binance_format},
    {"test_given_adding_receive_ts_fields_to_binance_msg_then_final_message_is_correct", &TestTradeQueue::test_given_adding_receive_ts_fields_to_binance_msg_then_final_message_is_correct},
    {"test_given_too_many_difference_depth_queue_instances_exists_when_creating_new_then_exception_is_thrown", &TestTradeQueue::test_given_too_many_difference_depth_queue_instances_exists_when_creating_new_then_exception_is_thrown},
    {"test_given_checking_amount_of_instances_when_get_instance_count_invocation_then_amount_is_correct", &TestTradeQueue::test_given_checking_amount_of_instances_when_get_instance_count_invocation_then_amount_is_correct},
    {"test_given_instances_amount_counter_reset_when_clear_instances_method_invocation_then_amount_is_zero", &TestTradeQueue::test_given_instances_amount_counter_reset_when_clear_instances_method_invocation_then_amount_is_zero},
    {"test_given_global_queue_when_initializing_trade_queue_then_srb_is_set_to_global_queue", &TestTradeQueue::test_given_global_queue_when_initializing_trade_queue_then_srb_is_set_to_global_queue},
    {"test_given_trade_message_and_global_queue_when_putting_message_then_message_is_added_to_local_queue", &TestTradeQueue::test_given_trade_message_and_global_queue_when_putting_message_then_message_is_added_to_local_queue},
    {"test_given_trade_messages_and_global_queue_when_using_queue_operations_then_operations_reflect_local_queue_state", &TestTradeQueue::test_given_trade_messages_and_global_queue_when_using_queue_operations_then_operations_reflect_local_queue_state},
    {"test_given_empty_local_queue_when_checking_queue_then_empty_and_get_nowait_raises_exception", &TestTradeQueue::test_given_empty_local_queue_when_checking_queue_then_empty_and_get_nowait_raises_exception},
    {"test_given_putting_message_when_putting_message_of_currently_accepted_stream_id_then_message_is_being_added_to_the_queue", &TestTradeQueue::test_given_putting_message_when_putting_message_of_currently_accepted_stream_id_then_message_is_being_added_to_the_queue},
    {"test_given_put_msg_from_no_longer_accepted_client_id_when_put_then_msg_is_not_added_to_the_queue", &TestTradeQueue::test_given_put_msg_from_no_longer_accepted_client_id_when_put_then_msg_is_not_added_to_the_queue},
    {"test_given_getting_message_signs_whilst_putting_message_when_get_message_signs_then_signs_are_returned_correctly", &TestTradeQueue::test_given_getting_message_signs_whilst_putting_message_when_get_message_signs_then_signs_are_returned_correctly},
    {"test_given_getting_messages_when_get_nowait_then_qsize_is_zero_and_got_list_is_ok", &TestTradeQueue::test_given_getting_messages_when_get_nowait_then_qsize_is_zero_and_got_list_is_ok},
    {"test_given_getting_from_queue_when_get_nowait_then_last_element_is_returned", &TestTradeQueue::test_given_getting_from_queue_when_get_nowait_then_last_element_is_returned},
    {"test_getting_with_no_wait_from_queue_when_method_invocation_then_last_element_is_returned", &TestTradeQueue::test_getting_with_no_wait_from_queue_when_method_invocation_then_last_element_is_returned},
    {"test_given_clearing_difference_depth_queue_when_invocation_then_qsize_equals_zero", &TestTradeQueue::test_given_clearing_difference_depth_queue_when_invocation_then_qsize_equals_zero},
    {"test_given_checking_empty_when_method_invocation_then_result_is_ok", &TestTradeQueue::test_given_checking_empty_when_method_invocation_then_result_is_ok},
    {"test_checking_size_when_method_invocation_then_result_is_ok", &TestTradeQueue::test_checking_size_when_method_invocation_then_result_is_ok},
  };
  return runQueueTests<TradeQueue>(argc, argv, tests);
}
